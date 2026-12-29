// SPDX-License-Identifier: MIT
#include "CopyProvider.hpp"
#ifdef ORCHARD_NESTED_COPY
#include "PCIState.hpp"
#endif
#include <IOKit/IOMapper.h>
#if !defined(ORCHARD_COPY_CARD) || defined(ORCHARD_CAPACITY_ONLY)
#error "The copy owner is isolated from the qualification driver"
#endif

namespace orchard::pascal::copy {
namespace {
uint64_t readToken(const uint64_t &word) {
    return __atomic_load_n(&word,__ATOMIC_ACQUIRE);
}
bool unique(const Allocation &a) {
    const auto &h=a.hold;
    const uint64_t *fields[]={&h.epoch,&h.fifoReady,&h.ticket,&a.ready,&a.reset,&a.lead};
    for (unsigned i=0;i<sizeof(fields)/sizeof(*fields);++i) {
        if (reinterpret_cast<uintptr_t>(fields[i])%alignof(uint64_t)) return false;
        for (unsigned j=0;j<i;++j) if (fields[i]==fields[j]) return false;
    }
    return &a.device.epoch==&h.epoch && &a.device.mapper==&h.mapper;
}
bool same(const Placement &x,const Placement &y) {
    const auto &s=x.slots,&t=y.slots;
    return x.generation==y.generation && x.ticket==y.ticket && x.ordinal==y.ordinal &&
        x.system.instance==y.system.instance && x.system.list==y.system.list &&
        x.system.userd==y.system.userd &&
        x.runlist==y.runlist && x.enabled==y.enabled && x.engineMask==y.engineMask &&
        s.vramBytes==t.vramBytes && s.instanceVram==t.instanceVram &&
        s.userdPoolVram==t.userdPoolVram && s.capacity==t.capacity && s.channel==t.channel &&
        s.group==t.group && s.runQueue==t.runQueue && x.lane.instance==y.lane.instance &&
        x.lane.engine==y.lane.engine && x.lane.list==y.lane.list && x.lane.pbdma==y.lane.pbdma;
}
}

#ifdef ORCHARD_NESTED_COPY
Config Reservation::sample(IOPCIDevice &pci) const {
    // FrameProbe may examine capacity and routes only before copy DMA.
    // Require the same parked MSI/PM snapshot, not a new capability walk.
    constexpr Config no{false,0xffff,-1};
    if (&pci!=&allocation_.device.pci || !intact() ||
        !dispatch_->cold_.isolation.copyState(pci,2) || !intact()) return no;
    auto state=checkedConfig(pci,[&] { return intact(); },[](uint16_t word) { return word==2; });
    return state.card && intact() && dispatch_->cold_.isolation.copyState(pci,2) &&
        intact() ? state : no;
}
#endif

bool Reservation::intact() const {
    const auto phase=__atomic_load_n(&phase_,__ATOMIC_ACQUIRE);
    if (phase!=unsigned(Phase::reading) && phase!=unsigned(Phase::verified)) return false;
    return permitted(phase==unsigned(Phase::reading) ? 0 : pool_.ticket);
}

#ifdef ORCHARD_COLD_JOB
bool Reservation::permitted(uint64_t expected) const {
    return contract(expected) && dispatch_->power_.running();
}

bool Reservation::contract(uint64_t expected) const {
#else
bool Reservation::permitted(uint64_t expected) const {
#endif
    const auto &a=allocation_;
    const auto &h=a.hold;
    const auto &g=pool_;
#ifdef ORCHARD_COLD_COPY
    if (!dispatch_ || !dispatch_->cold_.token || !dispatch_->cold_.token->live()) return false;
#endif
    const bool current=g.generation && g.ticket && readToken(a.lead)==expected && readToken(a.ready)==g.ticket &&
        readToken(h.epoch)==g.generation && readToken(h.fifoReady)==g.generation &&
        readToken(h.ticket)==g.ticket && !readToken(a.reset) && readToken(a.ready)==g.ticket &&
        readToken(a.lead)==expected && (!domain_ || domain_->same(a.device.mapper));
#ifdef ORCHARD_COLD_JOB
    return current;
#else
    return current && (!dispatch_ || dispatch_->power_.running());
#endif
}

bool Reservation::resetConfirmed() const {
    const auto &a=allocation_;
    const auto &h=a.hold;
    return !readToken(a.lead) && readToken(a.reset)==pool_.ticket && !readToken(a.ready) &&
        !readToken(h.ticket) && !readToken(h.fifoReady) && readToken(h.epoch)!=pool_.generation &&
        !readToken(a.lead) && readToken(a.reset)==pool_.ticket;
}

bool Reservation::apartFromTokens(const volatile void *p,size_t bytes) const {
    const auto &a=allocation_;
    const auto &h=a.hold;
    return (!domain_ || apart(p,bytes,domain_,sizeof(*domain_))) &&
        apart(p,bytes,&a.ready,sizeof(a.ready)) &&
        apart(p,bytes,&a.reset,sizeof(a.reset)) && apart(p,bytes,&h.epoch,sizeof(h.epoch)) &&
        apart(p,bytes,&h.fifoReady,sizeof(h.fifoReady)) && apart(p,bytes,&h.ticket,sizeof(h.ticket)) &&
        apart(p,bytes,&a.lead,sizeof(a.lead));
}

bool Reservation::admissible() const {
    const auto &a=allocation_;
#ifdef ORCHARD_COLD_COPY
    if (!dispatch_ || !dispatch_->cold_.token || !backing_ || !copies_) return false;
    const auto *t=dispatch_->cold_.token;
    if (!apartFromTokens(t,sizeof(*t)) || !apart(t,sizeof(*t),dispatch_,sizeof(*dispatch_)) ||
        !apart(t,sizeof(*t),storage_,length_) || !apart(t,sizeof(*t),backing_,sizeof(*backing_)) ||
        !apart(t,sizeof(*t),copies_,sizeof(*copies_))) return false;
#endif
    if ((system_ && (a.selection.channel || a.selection.group || a.selection.runQueue)) ||
        a.device.fence || (a.command!=6 && a.command!=0x406) || !unique(a) ||
        !apartFromTokens(storage_,length_)) return false;
    if (dispatch_ && (!apartFromTokens(dispatch_,sizeof(*dispatch_)) ||
        !apart(dispatch_,sizeof(*dispatch_),storage_,length_) ||
        !apart(dispatch_,sizeof(*dispatch_),backing_,sizeof(*backing_)) ||
        !apart(dispatch_,sizeof(*dispatch_),copies_,sizeof(*copies_)))) return false;
    if (!backing_ && !copies_) return true;
    return backing_ && copies_ && apart(backing_,sizeof(*backing_),copies_,sizeof(*copies_)) &&
        apart(backing_,sizeof(*backing_),storage_,length_) && apartFromTokens(backing_,sizeof(*backing_)) &&
        apart(copies_,sizeof(*copies_),storage_,length_) && apartFromTokens(copies_,sizeof(*copies_));
}

bool Reservation::separate(const volatile void *p,size_t bytes) const {
#ifdef ORCHARD_COLD_JOB
    return dispatch_ && dispatch_->cold_.token && dispatch_->cold_.token->separate(p,bytes) &&
           separateOwner(p,bytes);
}

bool Reservation::separateOwner(const volatile void *p,size_t bytes) const {
#endif
#ifdef ORCHARD_COLD_COPY
    if (!dispatch_ || !dispatch_->cold_.token ||
        !apart(p,bytes,dispatch_->cold_.token,sizeof(ColdTicket))) return false;
#endif
    if (!apart(p,bytes,storage_,length_) || !apartFromTokens(p,bytes) ||
        (dispatch_ && !apart(p,bytes,dispatch_,sizeof(*dispatch_)))) return false;
    if (__atomic_load_n(&phase_,__ATOMIC_ACQUIRE)!=unsigned(Phase::reading)) return true;
    return (!backing_ || apart(p,bytes,backing_,sizeof(*backing_))) &&
           (!copies_ || apart(p,bytes,copies_,sizeof(*copies_)));
}

bool Reservation::allowsSlots(const frame::RouteEvidence &evidence) const {
    if (!permitted(0) || size_.second.generation!=pool_.generation) return false;
    const auto &a=allocation_;
    if (system_) {
        Placement trial{};
        const auto *expected=dispatch_ ? &dispatch_->assignment_ : nullptr;
        return (!dispatch_ || dispatch_->continuous(size_,evidence)) &&
               placeSystem(size_,evidence,pool_.ticket,a.instance,expected,trial) &&
               (!dispatch_ || dispatch_->fresh()) && permitted(0);
    }
    // Dry placement only. No grant may survive a failed vacancy scan.
    frame::Grant trial{};
    return allocate(size_,evidence,pool_,a.selection,a.instance,trial) && permitted(0);
}

bool Reservation::survey(uint64_t previous) {
    unsigned state=unsigned(Phase::fresh);
    if (!__atomic_compare_exchange_n(&phase_,&state,unsigned(Phase::reading),false,
                                     __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) return false;
    const auto &a=allocation_;
    const auto read=[&]() {
        if (previous>UINT64_MAX-readings || !admissible() || !intact()) return false;
        // Never change PCI state on this read-only path.
        frame::Lease lease{pool_.generation,previous,a.base,uint16_t(a.command&~4u)};
        frame::Probe capacity;
#ifndef ORCHARD_COLD_COPY
        frame::RouteProbe route;
#endif
        if (!frame::measure(capacity,device(),lease,size_) || !intact()) return false;
        lease.previous=size_.second.ordinal;
        return route.take(device(),lease,a.hold.fifoReady,size_,routes_) && intact() &&
            (system_ || allocate(size_,routes_,pool_,a.selection,a.instance,grant_)) && intact();
    };
    const bool ok=read();
    __atomic_store_n(&phase_,unsigned(ok ? Phase::verified : Phase::failed),__ATOMIC_RELEASE);
    return ok;
}

bool Session::ready() const {
    return __atomic_load_n(&owner_.consumer_,__ATOMIC_ACQUIRE)==reinterpret_cast<uintptr_t>(this) &&
        owner_.intact();
}

bool Session::changeLead(bool enable) {
    const auto gen=owner_.pool_.generation;
    if (!memory_.leadHeld_ || !ready() || !card_.commandMatches(gen,!enable) || !ready())
        return false;
#ifdef ORCHARD_COLD_COPY
    auto *host=owner_.dispatch_;
    auto &pci=a_.device.pci;
    if (!host || !host->cold_.isolation.copyState(pci,enable ? 2 : 6) || !ready()) return false;
    auto granted=[&] { return (!enable || host->fresh()) && ready(); };
    auto readyTask=[&] { return host->accessible() && ready(); };
    const bool ok=enable ? changeCommand<2,6>(pci,granted,readyTask) :
                           changeCommand<6,2>(pci,granted,readyTask);
    return ok && ready() && host->cold_.isolation.copyState(pci,enable ? 6 : 2) &&
           ready() && card_.commandMatches(gen,enable) && ready();
#else
    // IOPCIFamily reports the previous bit, not success. Never retry a
    // contested transition or clear a bit acquired by another driver.
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    const bool prior=a_.device.pci.setBusLeadEnable(enable);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    return prior!=enable && ready() && card_.commandMatches(gen,enable) && ready();
#endif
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
    const auto result=status::inspect(s,id.channel,id.group,id.bindWord());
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
    const bool isolated=phase_==Phase::isolated && memory_.pinned_;
    const bool uncertain=phase_==Phase::uncertainPCI && !memory_.pinned_;
    return (isolated || uncertain) && memory_.leadHeld_ && id==id_ &&
        id.generation==owner_.pool_.generation && owner_.resetConfirmed();
}

Report Session::run(uint32_t tag) {
    return execute(tag,nullptr);
}

Report Session::execute(uint32_t tag,const Placement *prepared) {
    if (__atomic_load_n(&owner_.phase_,__ATOMIC_ACQUIRE)!=unsigned(Reservation::Phase::verified))
        return {Outcome::refused,kIOReturnNotReady,kIOReturnSuccess};
    // The service shares this reservation between all competing workers.
    // Even a preflight error consumes it; never recycle an old allocation.
    uintptr_t none=0;
    if (!__atomic_compare_exchange_n(&owner_.consumer_,&none,reinterpret_cast<uintptr_t>(this),
                                     false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE) ||
        owner_.system_!=(prepared!=nullptr) || memory_.used_!=owner_.system_)
        return {Outcome::refused,kIOReturnBusy,kIOReturnBusy};
#ifdef ORCHARD_COLD_JOB
    // The two caller-owned objects are protected from all mapped pages.
    // Check them against the worker itself, not against their own ranges.
    const auto outside=[&](const volatile void *p,size_t n) {
        return apart(p,n,this,sizeof(*this)) && owner_.separateOwner(p,n);
    };
    if (!unique(a_) || !outside(&copies_,sizeof(copies_)) || !outside(&memory_,sizeof(memory_)) ||
#else
    if (!unique(a_) || !admits(&copies_,sizeof(copies_)) || !admits(&memory_,sizeof(memory_)) ||
#endif
        !ready() || !card_.commandMatches(owner_.pool_.generation,false) || !ready())
        return {Outcome::refused,kIOReturnNotReady,kIOReturnSuccess};
    IOReturn cleanup=kIOReturnSuccess;
    if (prepared && (!same(*prepared,memory_.placement_) || !prepared->system.valid() ||
        prepared->generation!=owner_.pool_.generation || prepared->ticket!=owner_.pool_.ticket ||
        memory_.tag_!=tag)) return {Outcome::refused,kIOReturnBadArgument,kIOReturnSuccess};
    const auto rc=prepared ? memory_.verifyInitial(a_.hold) :
        memory_.prepare(a_.hold,owner_.size_,owner_.routes_,owner_.grant_,a_.instance,tag,cleanup);
    if (rc!=kIOReturnSuccess) return {Outcome::refused,rc,cleanup};
    if (!memory_.separate(this,sizeof(*this)) || !memory_.separate(owner_.storage_,owner_.length_) ||
        (owner_.dispatch_ && !memory_.separate(owner_.dispatch_,sizeof(*owner_.dispatch_))) ||
        !memory_.separate(&copies_,sizeof(copies_)) ||
        !memory_.separate(&a_.ready,sizeof(a_.ready)) || !memory_.separate(&a_.reset,sizeof(a_.reset)) ||
        !memory_.separate(&a_.lead,sizeof(a_.lead)) ||
        !ready() || !card_.commandMatches(owner_.pool_.generation,false) || !ready() ||
        (owner_.dispatch_ && !owner_.dispatch_->fresh()))
        return {Outcome::refused,kIOReturnNotReady,memory_.discard()};
    id_=memory_.binding();
    ordinal_=memory_.placement_.ordinal;
    memory_.leadHeld_=true;
    if (!changeLead(true)) {
        phase_=Phase::uncertainPCI;
        return {Outcome::isolated,kIOReturnIOError,kIOReturnBusy};
    }
    phase_=Phase::active;
    const auto result=card_.run();
    if (result==Outcome::isolated) return {result,kIOReturnSuccess,kIOReturnBusy};
    if (!changeLead(false)) {
        phase_=Phase::uncertainPCI;
        return {Outcome::isolated,kIOReturnSuccess,kIOReturnBusy};
    }
    memory_.leadHeld_=false;
    phase_=Phase::spent;
    cleanup=memory_.discard();
    if (cleanup==kIOReturnSuccess && !ready()) cleanup=kIOReturnNotReady;
    return {result,kIOReturnSuccess,cleanup};
}

Recovery Session::releaseAfterReset() {
    if (!resetConfirmed(id_)) return {Card::Cleanup::refused,kIOReturnBusy};
    auto bar=Card::Cleanup::refused;
    if (phase_==Phase::isolated) bar=card_.releaseAfterReset();
    else if ((card_.phase_==Card::Phase::fresh || card_.phase_==Card::Phase::released) &&
             !card_.count_ && !card_.unmapFailed_) bar=Card::Cleanup::released;
    if (bar==Card::Cleanup::refused) return {bar,kIOReturnBusy};
    memory_.leadHeld_=false;
    phase_=Phase::spent;
    __builtin_memset(&copies_,0,sizeof(copies_));
    return {bar,memory_.discard()};
}
}
