// SPDX-License-Identifier: MIT
#include "Runlist.hpp"
#include "FifoRegisters.hpp"

namespace orchard::pascal::channel {
ChannelCommand ChannelSteps::transition(const Binding &b,uint64_t ticket,ChannelReading r,bool retiring) {
    constexpr ChannelCommand reject{Action::refused};
    if (phase_==Phase::idle || phase_==Phase::failed || phase_==Phase::done ||
        r.generation!=b.generation || r.ticket!=ticket ||
        r.channel!=b.channel || r.group!=b.group || r.route!=commit_.idCount>>20 ||
        !r.exclusive || !r.drained || !r.faultFree ||
        !fifo::readable(r.schedule) || !fifo::readable(r.preemption) ||
        !r.ordinal || r.ordinal!=ordinal_+1 || r.nowUs<lastUs_ ||
        retiring!=(phase_>=Phase::live)) return reject;
    const bool initial=phase_==Phase::prepared;
    if (initial || phase_==Phase::live) {
        beganUs_=r.nowUs;
        waits_=0;
    }
    if (r.nowUs-beganUs_>=Runlist::budgetUs) return reject;
    lastUs_=r.nowUs;
    ordinal_=r.ordinal;

    const uint32_t bind=b.bindWord();
    const uint32_t slot=fifo::slot(b.channel);
    if (slot==UINT32_MAX || bind==UINT32_MAX || commit_.baseWord>>28!=uint32_t(b.target))
        return reject;
    if (r.instance!=((initial || phase_==Phase::unbinding) ? 0u : bind)) return reject;
    if (r.schedule&0x100000u) {
        if ((phase_!=Phase::inserting && phase_!=Phase::removing) ||
            (r.preemption&0x100000u) || ++waits_>Runlist::maxWaits) return reject;
        return {Action::wait};
    }
    if (r.preemption&0x100000u) {
        if (phase_!=Phase::preempting || ++waits_>Runlist::maxWaits) return reject;
        return {Action::wait};
    }
    // GP106 uses the GM107 channel operations: bind the instance only.
    // The runlist selector is in the commit, not the channel control.
    switch (phase_) {
    case Phase::prepared:
        if (!r.enginesIdle) return reject;
        phase_=Phase::binding;
        return {Action::bind,slot,0,bind};
    case Phase::binding:
        if (!r.enginesIdle) return reject;
        phase_=Phase::starting;
        return {Action::start,slot+4,fifo::enable,fifo::enable};
    case Phase::starting:
        if (!r.enginesIdle) return reject;
        phase_=Phase::inserting;
        return {Action::insert,0x2270,0,commit_.baseWord,commit_.idCount};
    case Phase::inserting:
        phase_=Phase::live;
        return {Action::online};
    case Phase::live:
        phase_=Phase::stopping;
        return {Action::stop,slot+4,fifo::disable,fifo::disable};
    case Phase::stopping:
        phase_=Phase::preempting;
        return {Action::preempt,0x2634,0,0x01000000u|b.group};
    case Phase::preempting:
        // No entries remain in this exclusive runlist. Reuse the pinned
        // page without rewriting it, and commit a count of zero.
        phase_=Phase::removing;
        return {Action::remove,0x2270,0,commit_.baseWord,commit_.idCount & ~0xfffffu};
    case Phase::removing:
        if (!r.enginesIdle) return reject;
        phase_=Phase::unbinding;
        return {Action::unbind,slot};
    case Phase::unbinding:
        if (!r.enginesIdle) return reject;
        phase_=Phase::done;
        return {Action::released};
    default: return reject;
    }
}
}
