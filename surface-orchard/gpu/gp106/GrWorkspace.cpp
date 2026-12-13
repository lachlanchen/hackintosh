// SPDX-License-Identifier: MIT
#include "GrWorkspace.hpp"

namespace orchard::pascal::gr {
namespace {
constexpr uint64_t branch = 1ULL << 29, leaf = 1ULL << 21;
constexpr uint64_t firstVA = vm::arena.gpuBase & ~(branch-1);
constexpr unsigned limit = 16;
static_assert(firstVA && firstVA+limit*leaf < vm::arena.gpuBase);
static_assert(page == 4096 && leaf/page == page/8);

size_t rounded(size_t bytes) { return (bytes+page-1) & ~size_t(page-1); }

bool distinct(uint64_t a, size_t n, uint64_t b, size_t m) {
    return a < b ? b-a >= n : a-b >= m;
}

bool validate(const Input &in, const channel::Image &base, const Overlay &overlay,
              const uint8_t *memory, size_t capacity, Workspace &w) {
    const auto &s = in.slots;
    const auto r = in.reservation;
    const auto *route=in.routing;
    if (!route || in.generation!=route->image.generation ||
        !consistent(route->first,route->second,route->image) ||
        !workspace(route->image.topology, in.golden.discoveredBytes, w) ||
        !in.golden.data || in.golden.bytes != in.golden.discoveredBytes ||
        !channel::validSlots(s) || !memory || capacity < w.bytes || !r.offset ||
        (r.offset & (page-1)) || r.bytes != w.bytes || r.offset >= s.vramBytes ||
        r.bytes > s.vramBytes-r.offset || !distinct(r.offset,r.bytes,s.instanceVram,page) ||
        !distinct(r.offset,r.bytes,s.userdPoolVram,s.capacity*channel::userdBytes)) return false;
    const uintptr_t addr[] = {reinterpret_cast<uintptr_t>(&in), reinterpret_cast<uintptr_t>(&base),
                              reinterpret_cast<uintptr_t>(&overlay), reinterpret_cast<uintptr_t>(memory),
                              reinterpret_cast<uintptr_t>(in.golden.data), reinterpret_cast<uintptr_t>(route)};
    const size_t sizes[] = {sizeof(in), sizeof(base), sizeof(overlay), w.bytes, in.golden.bytes, sizeof(*route)};
    for (unsigned i=0; i<sizeof(addr)/sizeof(*addr); ++i)
        for (unsigned j=0; j<i; ++j)
            if (!distinct(addr[i],sizes[i],addr[j],sizes[j])) return false;
    return true;
}

size_t offset(const Workspace &w, uint64_t va) {
    return w.tables*page + (va-firstVA);
}
}

bool workspace(const Topology &t, size_t n, Workspace &result) {
    Requirements req;
    if (!requirements(t,req) || n<page || n>maxContext || n%4) return false;
    const uint64_t bundle = firstVA + poolBytes;
    const uint64_t attrib = bundle + bundleBytes;
    const uint64_t patch = attrib + rounded(req.attribBytes);
    const size_t span = patch + page + rounded(n) - firstVA;
    const uint64_t tables = (span+leaf-1)/leaf;
    if (tables>limit) return false;
    result = {{{firstVA,poolBytes}, {bundle,bundleBytes}, {attrib,rounded(req.attribBytes)},
               {patch,page}}, {patch+page,rounded(n)}, static_cast<unsigned>(tables), span + tables*page};
    return true;
}

bool compose(const Input &in, channel::Image &base, Overlay &out, uint8_t *memory, size_t capacity) {
    Workspace w;
    if (!validate(in,base,out,memory,capacity,w) ||
        !channel::build(in.slots,in.maps,in.tag,base)) return false;
    for (size_t i=0; i<w.bytes; ++i) memory[i]=0;
    auto &patch=*reinterpret_cast<PatchPage *>(memory+offset(w,w.buffers.patch.va));
    const auto &topology=in.routing->image.topology;
    if (!encode(topology,w.buffers,patch) ||
        !specialize(topology,w.buffers,patch,in.golden,memory+offset(w,w.context.va),w.context.extent))
        return false;
    for (unsigned i=0; i<page; ++i) {
        out.instance[i]=base.instance[i];
        out.pd0[i]=base.training[vm::pd0*page+i];
    }
    // Pascal V2: the high half selects a small-page VRAM table. Its leaves
    // are valid, linear, privileged VRAM. Never map the page tables themselves.
    for (unsigned i=0; i<w.tables; ++i)
        put64(out.pd0+16*i+8, ((in.reservation.offset+i*page)>>4) | 2);
    const size_t pages=w.bytes/page-w.tables;
    for (size_t i=0; i<pages; ++i)
        put64(memory+i*8, ((in.reservation.offset+(w.tables+i)*page)>>4) | 0x21);
    put64(out.instance+0x210,w.context.va | 4);
    return true;
}

namespace {
uint64_t read(const uint8_t *data) {
    uint64_t x=0;
    for (unsigned i=0; i<8; ++i) x |= uint64_t(data[i])<<(8*i);
    return x;
}

bool verifyTemplate(const Input &in,const Workspace &w,const uint8_t *image) {
    Requirements req;
    if (!requirements(in.routing->image.topology,req)) return false;
    bool nonzero=false, nonFF=false;
    for (unsigned i=0; i<in.golden.bytes; i+=4) {
        uint8_t value[4];
        switch (i) {
        case 0x10: put32(value,req.patchPairs); break;
        case 0x14: put32(value,uint32_t(w.buffers.patch.va)); break;
        case 0x18: put32(value,uint32_t(w.buffers.patch.va>>32)); break;
        case 0x1c: put32(value,1); break;
        case 0x20: case 0x28: case 0x2c: case 0xf4: case 0xf8: put32(value,0); break;
        default:
            for (unsigned j=0; j<4; ++j) value[j]=in.golden.data[i+j];
            break;
        }
        for (unsigned j=0; j<4; ++j) {
            if (image[i+j]!=value[j]) return false;
            if (i>=0x100) { nonzero |= value[j]!=0; nonFF |= value[j]!=0xff; }
        }
    }
    for (size_t i=in.golden.bytes; i<w.context.extent; ++i)
        if (image[i]) return false;
    return nonzero && nonFF;
}
}

bool inspect(const Input &in, const channel::Image &base, const Overlay &out,
             const uint8_t *memory, size_t capacity) {
    Workspace w;
    if (!validate(in,base,out,memory,capacity,w) || !channel::trace(in.maps,in.tag,base)) return false;
    const auto &s=in.slots;
    if (read(base.instance+8)!=s.userdPoolVram+s.channel*channel::userdBytes ||
        read(base.instance+0xe8)!=s.channel ||
        read(base.runlist)!=((1u<<26)|(128u<<18)|(3u<<14)|(1u<<13)|s.group) ||
        read(base.runlist+8)!=(s.channel|(s.runQueue<<14)|((s.instanceVram>>12)<<32))) return false;
    for (auto b : base.userd) if (b) return false;
    for (unsigned i=0; i<page; i+=8) {
        const uint64_t expected=i==0x210 ? w.context.va|4 : read(base.instance+i);
        if (read(out.instance+i)!=expected) return false;
        if (i>=w.tables*16 && read(out.pd0+i)!=read(base.training+vm::pd0*page+i)) return false;
    }
    const size_t count=w.bytes/page-w.tables;
    for (unsigned table=0; table<w.tables; ++table) {
        const uint64_t high=read(out.pd0+table*16+8);
        if (read(out.pd0+table*16) || (high&255)!=2 ||
            (high>>8)!=(in.reservation.offset/page+table)) return false;
        const auto *entries=memory+table*page;
        for (unsigned slot=0; slot<512; ++slot) {
            const size_t index=table*512+slot;
            const uint64_t pte=read(entries+slot*8);
            if (index>=count) {
                if (pte) return false;
                continue;
            }
            if ((pte&255)!=0x21 || (pte>>8)!=in.reservation.offset/page+w.tables+index) return false;
        }
    }
    const size_t start=offset(w,w.buffers.patch.va);
    for (size_t i=w.tables*page; i<start; ++i) if (memory[i]) return false;
    const auto &patch=*reinterpret_cast<const PatchPage *>(memory+start);
    return verify(in.routing->image.topology,w.buffers,patch) &&
           verifyTemplate(in,w,memory+offset(w,w.context.va));
}
}
