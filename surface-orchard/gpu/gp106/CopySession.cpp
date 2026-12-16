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
        x.runlist==y.runlist && s.vramBytes==t.vramBytes && s.instanceVram==t.instanceVram &&
        s.userdPoolVram==t.userdPoolVram && s.capacity==t.capacity && s.channel==t.channel &&
        s.group==t.group && s.runQueue==t.runQueue && x.lane.instance==y.lane.instance &&
        x.lane.engine==y.lane.engine && x.lane.list==y.lane.list && x.lane.pbdma==y.lane.pbdma;
}
}

bool Session::ready() const {
    const auto &h=a_.hold;
    const auto &g=owner_.pool_;
    return __atomic_load_n(&owner_.consumer_,__ATOMIC_ACQUIRE)==reinterpret_cast<uintptr_t>(this) &&
        g.generation && g.ticket && readToken(a_.ready)==g.ticket &&
        readToken(h.epoch)==g.generation && readToken(h.fifoReady)==g.generation &&
        readToken(h.ticket)==g.ticket && !readToken(a_.reset) && readToken(a_.ready)==g.ticket;
}

bool Session::admits(const volatile void *p,size_t bytes) const {
    return apart(p,bytes,this,sizeof(*this)) && apart(p,bytes,&owner_,sizeof(owner_)) &&
        apart(p,bytes,&a_.ready,sizeof(a_.ready)) && apart(p,bytes,&a_.reset,sizeof(a_.reset));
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

Report Session::run(const frame::Reading &size,const frame::RouteEvidence &route,uint32_t tag) {
    // The service shares this reservation between all competing workers.
    // Even a preflight error consumes it; never recycle an old allocation.
    uintptr_t none=0;
    if (!__atomic_compare_exchange_n(&owner_.consumer_,&none,reinterpret_cast<uintptr_t>(this),
                                     false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE) || memory_.used_)
        return {Outcome::refused,kIOReturnBusy,kIOReturnBusy};
    if (!unique(a_) || !admits(&copies_,sizeof(copies_)) || !admits(&memory_,sizeof(memory_)) ||
        !ready() || !card_.preflight(owner_.pool_.generation) || !ready())
        return {Outcome::refused,kIOReturnNotReady,kIOReturnSuccess};
    frame::Grant grant{};
    if (!allocate(size,route,owner_.pool_,a_.selection,a_.instance,grant))
        return {Outcome::refused,kIOReturnBadArgument,kIOReturnSuccess};
    IOReturn cleanup=kIOReturnSuccess;
    const auto rc=memory_.prepare(a_.hold,size,route,grant,a_.instance,tag,cleanup);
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
