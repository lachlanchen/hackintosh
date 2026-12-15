// SPDX-License-Identifier: MIT
#include "Runlist.hpp"

namespace orchard::pascal::channel {
static_assert(page==4096 && sizeof(Image::runlist)==16);

Runlist::Runlist(QueueBacking &q,const frame::Arena &arena,frame::Grant grant)
    :queue_(q),arena_(arena),grant_(grant),serial_(q.serial_) {}

bool Runlist::encode(const gr::Input &in,const Image &base,const gr::Overlay &overlay,
                     const uint8_t *workspace,size_t bytes,RunlistReading a,RunlistReading b,
                     const uint8_t *snapshot,size_t length,RunlistCommand &out) {
    if (consumed_) return false;
    consumed_=true;
    if (!serial_ || queue_.serial_!=serial_ || !queue_.claimed() ||
        queue_.pinned() || queue_.runlistAttempted_) return false;
    // A new wrapper around the same claim must not recover a refused bind.
    queue_.runlistAttempted_=true;
    gr::Reservation pageInVram{};
    const auto &id=queue_.identity_;
    if (!snapshot || length!=page || queue_.verified() || !queue_.backing() ||
        !arena_.runlist(grant_,in,pageInVram) || pageInVram.bytes!=page ||
        !pageInVram.offset || pageInVram.offset%page || pageInVram.offset>=vaLimit ||
        id.generation!=grant_.generation || id.instance!=in.slots.instanceVram ||
        id.userd!=in.slots.userdPoolVram+in.slots.channel*userdBytes ||
        id.channel!=grant_.channel || id.group!=grant_.group || id.runQueue!=grant_.runQueue ||
        id.root!=in.maps.training[vm::root] || id.tag!=in.tag || !queue_.matchesPages(in.maps))
        return false;
    if (a.ordinal<=in.routing->image.ordinal || !b.ordinal || b.ordinal!=a.ordinal+1 ||
        a.generation!=id.generation || a.generation!=b.generation ||
        a.ticket!=grant_.ticket || a.ticket!=b.ticket ||
        a.offset!=pageInVram.offset || a.offset!=b.offset ||
        !a.idle || !b.idle || !a.exclusive || !b.exclusive ||
        a.id>=16 || a.id!=b.id || a.queues!=b.queues || (a.queues&~3u) ||
        id.runQueue>1 || !(a.queues&(1u<<id.runQueue))) return false;
    if (!gr::inspect(in,base,overlay,workspace,bytes)) return false;
    for (unsigned i=0;i<page;++i)
        if (snapshot[i]!=(i<sizeof(base.runlist) ? base.runlist[i] : 0)) return false;
    if (queue_.checkQueue(id.root)!=kIOReturnSuccess) return false;

    // Pascal VRAM target is zero. Count entries, not bytes or channels.
    out={uint32_t(a.offset>>12),(a.id<<20)|2u};
    commit_=out;
    ordinal_=b.ordinal;
    phase_=Phase::prepared;
    return true;
}

ChannelCommand Runlist::refuse() {
    if (serial_==queue_.serial_ && phase_==Phase::live && queue_.dispatch_==QueueBacking::Dispatch::online)
        queue_.dispatch_=QueueBacking::Dispatch::uncertain;
    phase_=Phase::failed;
    consumed_=true;
    return {Action::refused};
}

ChannelCommand Runlist::advance(const gr::Input &in,ChannelReading r,bool retiring) {
    using Dispatch=QueueBacking::Dispatch;
    const auto &b=queue_.identity_;
    if (phase_==Phase::idle || phase_==Phase::failed || phase_==Phase::done ||
        !serial_ || queue_.serial_!=serial_ || !queue_.claimed() ||
        !queue_.runlistAttempted_ || !arena_.contains(grant_,in) ||
        !queue_.matchesPages(in.maps) || b.tag!=in.tag ||
        r.generation!=b.generation || r.ticket!=grant_.ticket ||
        r.channel!=b.channel || r.group!=b.group || r.route!=commit_.idCount>>20 ||
        !r.exclusive || !r.drained || !r.faultFree ||
        r.schedule==UINT32_MAX || r.preemption==UINT32_MAX ||
        !r.ordinal || r.ordinal!=ordinal_+1 || r.nowUs<lastUs_ ||
        retiring!=(phase_>=Phase::live)) return refuse();
    const bool initial=phase_==Phase::prepared;
    const auto wanted=initial ? Dispatch::idle : phase_==Phase::live ? Dispatch::online : Dispatch::uncertain;
    if (queue_.dispatch_!=wanted) return refuse();
    if (initial || phase_==Phase::live) {
        beganUs_=r.nowUs;
        waits_=0;
    }
    if (r.nowUs-beganUs_>=budgetUs) return refuse();
    lastUs_=r.nowUs;
    ordinal_=r.ordinal;

    const uint32_t bind=0x80000000u | uint32_t(b.instance>>12);
    const uint32_t slot=0x800000u + b.channel*8;
    if (r.instance!=((initial || phase_==Phase::unbinding) ? 0u : bind)) return refuse();
    if (r.schedule&0x100000u) {
        if ((phase_!=Phase::inserting && phase_!=Phase::removing) ||
            (r.preemption&0x100000u) || ++waits_>maxWaits) return refuse();
        return {Action::wait};
    }
    if (r.preemption&0x100000u) {
        if (phase_!=Phase::preempting || ++waits_>maxWaits) return refuse();
        return {Action::wait};
    }
    // GP106 uses the GM107 channel operations: bind the instance only.
    // The runlist selector is in the commit, not the channel control.
    switch (phase_) {
    case Phase::prepared:
        if (!r.enginesIdle || queue_.verified() || !queue_.backing()) return refuse();
        queue_.dispatch_=Dispatch::uncertain;
        phase_=Phase::binding;
        return {Action::bind,slot,0,bind};
    case Phase::binding:
        if (!r.enginesIdle || !queue_.backing()) return refuse();
        phase_=Phase::starting;
        return {Action::start,slot+4,0x400,0x400};
    case Phase::starting:
        if (!r.enginesIdle || !queue_.backing()) return refuse();
        phase_=Phase::inserting;
        return {Action::insert,0x2270,0,commit_.vramPage,commit_.idCount};
    case Phase::inserting:
        if (!queue_.backing()) return refuse();
        queue_.dispatch_=Dispatch::online;
        phase_=Phase::live;
        return {Action::online};
    case Phase::live:
        queue_.dispatch_=Dispatch::uncertain;
        phase_=Phase::stopping;
        return {Action::stop,slot+4,0x800,0x800};
    case Phase::stopping:
        phase_=Phase::preempting;
        return {Action::preempt,0x2634,0,0x01000000u|b.group};
    case Phase::preempting:
        // No entries remain in this exclusive runlist. Reuse the pinned
        // page without rewriting it, and commit a count of zero.
        phase_=Phase::removing;
        return {Action::remove,0x2270,0,commit_.vramPage,commit_.idCount & ~0xfffffu};
    case Phase::removing:
        if (!r.enginesIdle) return refuse();
        phase_=Phase::unbinding;
        return {Action::unbind,slot};
    case Phase::unbinding:
        if (!r.enginesIdle) return refuse();
        queue_.dispatch_=Dispatch::idle;
        phase_=Phase::done;
        return {Action::released};
    default: return refuse();
    }
}
}
