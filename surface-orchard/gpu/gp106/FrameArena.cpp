// SPDX-License-Identifier: MIT
#include "FrameArena.hpp"

namespace orchard::pascal::frame {
namespace {
constexpr uint64_t boardBytes=6ULL<<30, head=256*1024, tail=1024*1024;
#ifndef ORCHARD_CAPACITY_ONLY
constexpr uint64_t bank=firmware::Plan::bankBytes;
constexpr uint64_t scratchVA=0x140000000ULL;
static_assert(bank==head && bank%page==0);
uint64_t rounded(uint64_t n,uint64_t align) { return (n+align-1)&~(align-1); }
bool slotsMatch(const channel::Slots &a,const channel::Slots &b) {
    return a.vramBytes==b.vramBytes && a.instanceVram==b.instanceVram &&
           a.userdPoolVram==b.userdPoolVram && a.capacity==b.capacity &&
           a.channel==b.channel && a.group==b.group && a.runQueue==b.runQueue;
}
#endif
}

bool capacity(Sample a,Sample b,Capacity &out) {
    if (!a.generation || a.generation!=b.generation || !a.ordinal || !b.ordinal || b.ordinal!=a.ordinal+1 ||
        a.boot0!=0x136000a1 || a.boot0!=b.boot0 || a.sizeWord!=b.sizeWord ||
        (a.sizeWord & ~0x400003ffu)) return false;
    const auto magnitude=uint64_t((a.sizeWord>>4)&63);
    const uint64_t nominal=magnitude<<(20+(a.sizeWord&15));
    if (nominal!=boardBytes) return false;
    const uint64_t limit=(a.sizeWord&0x40000000u) ? nominal/16*15 : nominal;
    out={nominal,limit,{head,limit-head-tail}};
    return true;
}

#ifndef ORCHARD_CAPACITY_ONLY
bool Arena::same(Grant g) const {
    return grant_.generation==g.generation && grant_.ticket==g.ticket &&
           grant_.extent.offset==g.extent.offset && grant_.extent.bytes==g.extent.bytes &&
           grant_.channels==g.channels && grant_.channel==g.channel &&
           grant_.group==g.group && grant_.runQueue==g.runQueue;
}

void Arena::invalidate() {
    phase_=Phase::closed;
    pinned_=false;
    maps_={};
    grant_={};
    measured_=0;
    plan_={};
    first_={};
    second_={};
    context_=0;
}

bool Arena::begin(Sample a,Sample b,Grant g,firmware::BankPlacement &out) {
    Capacity cap{};
    const auto range=g.extent;
    if (phase_!=Phase::empty || !capacity(a,b,cap) || b.ordinal>~uint64_t(0)-2 ||
        !g.ticket || g.generation!=a.generation ||
        !g.channels || g.channels>4096 || g.channel>=g.channels || g.group>=g.channels ||
        g.runQueue>1 || ((range.offset|range.bytes)&(page-1)) ||
        range.offset<cap.interior.offset || range.offset>=cap.addressable-tail ||
        range.bytes>cap.addressable-tail-range.offset) {
        invalidate();
        return false;
    }
    const uint64_t aligned=rounded(range.offset,bank);
    const firmware::BankPlacement pair{aligned,2*bank,cap.addressable};
    if (!pair.valid() || aligned+2*bank>range.offset+range.bytes) {
        invalidate();
        return false;
    }
    grant_=g;
    measured_=b.ordinal;
    plan_.banks=pair;
    phase_=Phase::bank;
    out=pair;
    return true;
}

bool Arena::place(Grant g,const gr::Routing &route,gr::fecs::Sizes sizes,Placement &out) {
    gr::Workspace w{};
    if (phase_!=Phase::bank || !same(g) || route.image.generation!=g.generation ||
        route.first.ordinal<=measured_ ||
        !gr::consistent(route.first,route.second,route.image) ||
        !sizes.zcull || !sizes.perfmon || ((sizes.zcull|sizes.perfmon)&3) ||
        sizes.zcull>gr::maxContext || sizes.perfmon>gr::maxContext ||
        !gr::workspace(route.image.topology,sizes.context,w)) {
        invalidate();
        return false;
    }
    // Sizes are now bounded and the grant ends below the board limit.
    // Reserve a whole page for the 16-byte runlist and pad the USERD pool.
    const auto banks=plan_.banks;
    const uint64_t instance=banks.shadowStart+banks.allocationBytes;
    const uint64_t pool=instance+page;
    const uint64_t list=pool+rounded(g.channels*channel::userdBytes,page);
    const uint64_t scratch=list+page;
    const uint64_t bytes=gr::fecs::reserved+rounded(sizes.context,page);
    const uint64_t workspace=scratch+bytes;
    const uint64_t limit=g.extent.offset+g.extent.bytes;
    const channel::Slots slots{banks.memoryLimit,instance,pool,g.channels,g.channel,g.group,g.runQueue};
    if (!channel::validSlots(slots) || !w.bytes || w.bytes%page ||
        workspace>=limit || w.bytes>limit-workspace) {
        invalidate();
        return false;
    }
    // Separate VRAM root, PD2, two PD1/PD0 pairs and only the leaves
    // needed for scratch and the page pool, bundle and attribute buffers.
    constexpr uint64_t leaf=1ULL<<21;
    const uint64_t start=workspace+w.bytes;
    const uint64_t working=w.buffers.patch.va-w.buffers.pagePool.va;
    const uint64_t tables=6+rounded(bytes,leaf)/leaf+rounded(working,leaf)/leaf;
    if (!working || tables*page>limit-start) {
        invalidate();
        return false;
    }
    plan_.storage={slots,{scratch,bytes},scratchVA};
    plan_.runlist={list,page};
    plan_.workspace={workspace,w.bytes};
    plan_.temporary={start,tables*page};
    plan_.userd=pool+g.channel*channel::userdBytes;
    first_=route.first;
    second_=route.second;
    context_=sizes.context;
    phase_=Phase::placed;
    out=plan_;
    return true;
}

bool Arena::matches(Grant g,const gr::Input &in) const {
    if (pinned_) {
        if (maps_.fifoIOVA!=in.maps.fifoIOVA) return false;
        for (unsigned i=0;i<vm::pages;++i)
            if (maps_.training[i]!=in.maps.training[i]) return false;
    }
    return phase_==Phase::placed && same(g) && in.generation==g.generation &&
           slotsMatch(plan_.storage.slots,in.slots) &&
           in.reservation.offset==plan_.workspace.offset && in.reservation.bytes==plan_.workspace.bytes &&
           in.routing && gr::consistent(first_,second_,in.routing->image) &&
           gr::consistent(in.routing->first,in.routing->second,in.routing->image);
}

bool Arena::contains(Grant g,const gr::Input &in) const {
    return matches(g,in) && in.golden.discoveredBytes==context_ &&
           in.golden.bytes==context_ && in.golden.data;
}

bool Arena::runlist(Grant g,const gr::Input &in,gr::Reservation &out) const {
    if (!contains(g,in)) return false;
    out=plan_.runlist;
    return true;
}

bool Arena::initial(Grant g,const gr::Input &in,gr::fecs::Binding binding,
                    Placement &placement,gr::Workspace &workspace) const {
    const auto &s=plan_.storage;
    if (!matches(g,in) || in.golden.discoveredBytes || in.golden.bytes || in.golden.data ||
        binding.pointer!=((s.scratchVA+gr::fecs::reserved)|4) ||
        binding.instance!=(0x80000000u|uint32_t(s.slots.instanceVram>>12)) ||
        !gr::workspace(in.routing->image.topology,context_,workspace)) return false;
    placement=plan_;
    return true;
}
#endif
}
