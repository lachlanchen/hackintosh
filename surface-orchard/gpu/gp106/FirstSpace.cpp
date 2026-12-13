// SPDX-License-Identifier: MIT
#include "FirstSpace.hpp"

namespace orchard::pascal::frame::initial {
namespace {
constexpr uint64_t leaf=uint64_t(1)<<21, span=uint64_t(1)<<29;
static_assert(vaLimit==(1ULL<<40) && page==4096);

struct Branch { uint64_t va, fb; unsigned pages, first, leaves; };
struct Layout { gr::Reservation root; Branch regions[2]; };

bool disjoint(const void *a,size_t n,const Mirror &mirror) {
    const auto x=reinterpret_cast<uintptr_t>(a), y=reinterpret_cast<uintptr_t>(&mirror);
    return x && (x<y ? y-x>=n : x-y>=sizeof(mirror));
}

bool layout(const Input &in,const Mirror &mirror,Layout &result) {
    Placement p{};
    gr::Workspace w{};
    if (!disjoint(&in,sizeof(in),mirror) || !disjoint(&in.arena,sizeof(in.arena),mirror) ||
        !disjoint(&in.channel,sizeof(in.channel),mirror) ||
        !disjoint(in.channel.routing,sizeof(gr::Routing),mirror) ||
        !in.arena.initial(in.grant,in.channel,in.binding,p,w)) return false;
    const auto &s=p.storage;
    const uint64_t working=w.buffers.patch.va-w.buffers.pagePool.va;
    if (!working || working+w.tables*page>=p.workspace.bytes ||
        (s.scratchVA>>38)==(w.buffers.pagePool.va>>38)) return false;
    result.root=p.temporary;
    unsigned next=6;
    auto region=[&](unsigned n,uint64_t va,uint64_t fb,uint64_t bytes) {
        if (!va || va>=vaLimit || va%span || !bytes || bytes>span || bytes%page ||
            !fb || fb%page || fb>=result.root.offset || bytes>result.root.offset-fb) return false;
        const unsigned leaves=unsigned((bytes+leaf-1)/leaf);
        result.regions[n]={va,fb,unsigned(bytes/page),next,leaves};
        next+=leaves;
        return true;
    };
    return region(0,s.scratchVA,s.scratch.offset,s.scratch.bytes) &&
           region(1,w.buffers.pagePool.va,p.workspace.offset+w.tables*page,working) &&
           next<=capacity && result.root.bytes==next*page;
}

uint64_t read64(const uint8_t *p) {
    uint64_t v=0;
    for (unsigned i=0;i<8;++i) v|=uint64_t(p[i])<<(8*i);
    return v;
}
}

bool encode(const Input &in,Mirror &out) {
    Layout m{};
    if (!layout(in,out,m)) return false;
    __builtin_memset(&out,0,sizeof(out));
    put64(out.instance+0x200,m.root.offset|0xc00);
    put64(out.instance+0x208,vaLimit-1);
    put64(out.instance+0x210,in.binding.pointer);
    auto directory=[&](unsigned parent,unsigned at,unsigned child) {
        put64(out.tables+parent*page+at,((m.root.offset+child*page)>>4)|2);
    };
    directory(0,0,1);
    for (unsigned i=0;i<2;++i) {
        const auto &b=m.regions[i];
        const unsigned upper=2+i*2;
        directory(1,((b.va>>38)&511)*8,upper);
        directory(upper,((b.va>>29)&511)*8,upper+1);
        for (unsigned j=0;j<b.leaves;++j)
            directory(upper+1,16*j+8,b.first+j);
        // Both domains are restricted to privileged, linear 4 KiB pages.
        for (unsigned j=0;j<b.pages;++j)
            put64(out.tables+b.first*page+j*8,((b.fb+j*page)>>4)|0x21);
    }
    return true;
}

bool inspect(const Input &in,const Mirror &mirror) {
    Layout m{};
    if (!layout(in,mirror,m)) return false;
    for (unsigned i=0;i<page;i+=8) {
        const uint64_t word=i==0x200 ? m.root.offset|0xc00 :
                            i==0x208 ? vaLimit-1 : i==0x210 ? in.binding.pointer : 0;
        if (read64(mirror.instance+i)!=word) return false;
    }
    // Validate each descriptor before following its target. Never translate
    // a supplied framebuffer address into a CPU pointer, even in the test.
    unsigned expected=5;
    for (unsigned r=0;r<2;++r) {
        const auto &b=m.regions[r];
        expected+=b.leaves+b.pages;
        for (unsigned n=0;n<b.pages;++n) {
            const uint64_t va=b.va+uint64_t(n)*page;
            const uint8_t *table=mirror.tables;
            auto down=[&](unsigned offset,unsigned child) {
                const uint64_t pde=read64(table+offset);
                if ((pde&255)!=2 || (pde>>8)!=m.root.offset/page+child) return false;
                table=mirror.tables+child*page;
                return true;
            };
            if (!down(((va>>47)&3)*8,1) || !down(((va>>38)&511)*8,2+r*2) ||
                !down(((va>>29)&511)*8,3+r*2) ||
                !down(((va>>21)&255)*16+8,b.first+n/512)) return false;
            const uint64_t pte=read64(table+((va>>12)&511)*8);
            if ((pte&255)!=0x21 || (pte>>8)!=b.fb/page+n) return false;
        }
    }
    // Includes all unused entries, both halves of PD0 and unused tail pages.
    unsigned actual=0;
    for (unsigned i=0;i<sizeof(mirror.tables);i+=8) actual+=read64(mirror.tables+i)!=0;
    return actual==expected;
}
}
