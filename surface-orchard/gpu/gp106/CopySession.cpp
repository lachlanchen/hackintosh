// SPDX-License-Identifier: MIT
#include "CopySession.hpp"

namespace orchard::pascal::copy {
namespace {
uint64_t readToken(const uint64_t &word) {
    return __atomic_load_n(&word,__ATOMIC_ACQUIRE);
}
bool unique(const Allocation &a) {
    const auto &h=a.hold;
    const uint64_t *fields[]={&h.epoch,&h.fifoReady,&h.ticket,&a.ready,&a.reset};
    for (unsigned i=0;i<sizeof(fields)/sizeof(*fields);++i) {
        if (reinterpret_cast<uintptr_t>(fields[i])%alignof(uint64_t)) return false;
        for (unsigned j=0;j<i;++j) if (fields[i]==fields[j]) return false;
    }
    return &a.device.epoch==&h.epoch && &a.device.mapper==&h.mapper;
}
bool same(const Placement &x,const Placement &y) {
    const auto &s=x.slots,&t=y.slots;
    return x.generation==y.generation && x.ticket==y.ticket && x.ordinal==y.ordinal &&
        x.runlist==y.runlist && x.enabled==y.enabled && x.engineMask==y.engineMask &&
        s.vramBytes==t.vramBytes && s.instanceVram==t.instanceVram &&
        s.userdPoolVram==t.userdPoolVram && s.capacity==t.capacity && s.channel==t.channel &&
        s.group==t.group && s.runQueue==t.runQueue && x.lane.instance==y.lane.instance &&
        x.lane.engine==y.lane.engine && x.lane.list==y.lane.list && x.lane.pbdma==y.lane.pbdma;
}
}

bool Reservation::intact() const {
    const auto &a=allocation_;
    const auto &h=a.hold;
    const auto &g=pool_;
    return g.generation && g.ticket && readToken(a.ready)==g.ticket &&
        readToken(h.epoch)==g.generation && readToken(h.fifoReady)==g.generation &&
        readToken(h.ticket)==g.ticket && !readToken(a.reset) && readToken(a.ready)==g.ticket;
}

bool Reservation::separate(const volatile void *p,size_t bytes) const {
    const auto &a=allocation_;
    const auto &h=a.hold;
    return apart(p,bytes,this,sizeof(*this)) && apart(p,bytes,&a.ready,sizeof(a.ready)) &&
        apart(p,bytes,&a.reset,sizeof(a.reset)) && apart(p,bytes,&h.epoch,sizeof(h.epoch)) &&
        apart(p,bytes,&h.fifoReady,sizeof(h.fifoReady)) && apart(p,bytes,&h.ticket,sizeof(h.ticket));
}

bool Reservation::survey(uint64_t previous) {
    unsigned state=unsigned(Phase::fresh);
    if (!__atomic_compare_exchange_n(&phase_,&state,unsigned(Phase::reading),false,
                                     __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) return false;
    const auto &a=allocation_;
    const auto read=[&]() {
        if (previous>UINT64_MAX-readings || a.device.fence || (a.command!=6 && a.command!=0x406) ||
            !unique(a) || !intact()) return false;
        // The only permitted change between survey and transfer is master
        // enable, by the separate power owner. Never change PCI state here.
        frame::Lease lease{pool_.generation,previous,a.base,uint16_t(a.command&~4u)};
        frame::Probe capacity;
        frame::RouteProbe route;
        if (!frame::measure(capacity,device(),lease,size_) || !intact()) return false;
        lease.previous=size_.second.ordinal;
        return route.take(device(),lease,a.hold.fifoReady,size_,routes_) && intact() &&
            allocate(size_,routes_,pool_,a.selection,a.instance,grant_) && intact();
    };
    const bool ok=read();
    __atomic_store_n(&phase_,unsigned(ok ? Phase::verified : Phase::failed),__ATOMIC_RELEASE);
    return ok;
}

bool Session::ready() const {
    return __atomic_load_n(&owner_.consumer_,__ATOMIC_ACQUIRE)==reinterpret_cast<uintptr_t>(this) &&
        owner_.intact();
}

bool Session::admits(const volatile void *p,size_t bytes) const {
    return apart(p,bytes,this,sizeof(*this)) && owner_.separate(p,bytes);
}

bool Session::held(const Binding &id,const Placement &p) const {
    return phase_==Phase::active && id==id_ && memory_.pinned_ &&
        memory_.current(a_.hold) && same(p,memory_.placement_) && ready();
}

bool Session::synchronize(const Binding &id,const Placement &p,const status::Sample &s,Observation &out) {
    if (!held(id,p) || ordinal_==UINT64_MAX) return false;
    const auto result=status::inspect(s,id.channel,id.group,0x80000000u|uint32_t(id.instance>>12));
    if (result==status::Result::reject) return false;
    // A same-function read, in addition to Card's surrounding MMIO reads.
    // Neither this read nor a CPU fence replaces the GPU cache operations.
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    const auto vendor=a_.device.pci.configRead16(kIOPCIConfigVendorID);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    if (vendor!=0x10de || !held(id,p)) return false;
    out={id.generation,p.ticket,++ordinal_,p.lane,true,true,result==status::Result::idle};
    return true;
}

void Session::isolate(const Binding &id) {
    if (phase_==Phase::active && id==id_) phase_=Phase::isolated;
}

bool Session::resetConfirmed(const Binding &id) const {
    const auto &h=a_.hold;
    return phase_==Phase::isolated && id==id_ && memory_.pinned_ &&
        readToken(a_.reset)==owner_.pool_.ticket && !readToken(a_.ready) &&
        !readToken(h.ticket) && !readToken(h.fifoReady) &&
        readToken(h.epoch)!=id_.generation && readToken(a_.reset)==owner_.pool_.ticket;
}

Report Session::run(uint32_t tag) {
    if (__atomic_load_n(&owner_.phase_,__ATOMIC_ACQUIRE)!=unsigned(Reservation::Phase::verified))
        return {Outcome::refused,kIOReturnNotReady,kIOReturnSuccess};
    // The service shares this reservation between all competing workers.
    // Even a preflight error consumes it; never recycle an old allocation.
    uintptr_t none=0;
    if (!__atomic_compare_exchange_n(&owner_.consumer_,&none,reinterpret_cast<uintptr_t>(this),
                                     false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE) || memory_.used_)
        return {Outcome::refused,kIOReturnBusy,kIOReturnBusy};
    if (!unique(a_) || !admits(&copies_,sizeof(copies_)) || !admits(&memory_,sizeof(memory_)) ||
        !ready() || !card_.preflight(owner_.pool_.generation) || !ready())
        return {Outcome::refused,kIOReturnNotReady,kIOReturnSuccess};
    const auto &grant=owner_.grant_;
    IOReturn cleanup=kIOReturnSuccess;
    const auto rc=memory_.prepare(a_.hold,owner_.size_,owner_.routes_,grant,a_.instance,tag,cleanup);
    if (rc!=kIOReturnSuccess) return {Outcome::refused,rc,cleanup};
    if (!memory_.separate(this,sizeof(*this)) || !memory_.separate(&owner_,sizeof(owner_)) ||
        !memory_.separate(&a_.ready,sizeof(a_.ready)) || !memory_.separate(&a_.reset,sizeof(a_.reset)) ||
        !ready() || !card_.preflight(grant.generation) || !ready())
        return {Outcome::refused,kIOReturnNotReady,memory_.discard()};
    id_=memory_.binding();
    ordinal_=memory_.placement_.ordinal;
    phase_=Phase::active;
    const auto result=card_.run();
    if (result==Outcome::isolated) return {result,kIOReturnSuccess,kIOReturnBusy};
    phase_=Phase::spent;
    cleanup=memory_.discard();
    if (cleanup==kIOReturnSuccess && !ready()) cleanup=kIOReturnNotReady;
    return {result,kIOReturnSuccess,cleanup};
}

Recovery Session::releaseAfterReset() {
    if (phase_!=Phase::isolated) return {Card::Cleanup::refused,kIOReturnBusy};
    const auto bar=card_.releaseAfterReset();
    if (bar==Card::Cleanup::refused) return {bar,kIOReturnBusy};
    phase_=Phase::spent;
    __builtin_memset(&copies_,0,sizeof(copies_));
    return {bar,memory_.discard()};
}
}
