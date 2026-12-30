// SPDX-License-Identifier: MIT
#include "ScheduledEngine.hpp"

namespace orchard::pascal::channel {
ScheduledEngine::ScheduledEngine(QueueBacking &queue, const frame::Arena &arena, frame::Grant grant,
                                 ScheduleImage image, EngineOwner &mapping, SchedulerPort &device)
    :list_(queue,arena,grant),image_(image),mapping_(mapping),device_(device) {}

bool ScheduledEngine::timely(SubmissionWindow window) {
    const auto now=nowUs();
    if (now<last_ || !window.open(now)) return false;
    last_=now;
    return true;
}

bool ScheduledEngine::drive(bool retiring, SubmissionWindow window) {
    // A transition contains at most four device operations, the pending
    // waits, and one terminal observation. No retry of a failed action.
    for (unsigned i=0;i<Runlist::maxWaits+5;++i) {
        ChannelReading r{};
        if (!mapping_.current(id_,block_) || !timely(window) || !device_.sample(id_,r) ||
            r.nowUs<last_ || !timely(window) || r.nowUs>last_) return false;
        const ChannelCommand command=list_.advance(image_.input,r,retiring);
        if (command.action==Action::refused || !mapping_.current(id_,block_) || !timely(window)) return false;
        if (command.action==Action::online || command.action==Action::released)
            return command.action==(retiring ? Action::released : Action::online);
        if (!device_.perform(id_,r,command,window) || !timely(window)) return false;
    }
    return false;
}

bool ScheduledEngine::acquire(const Binding &id, UserdBlock &out) {
    if (phase_!=Phase::fresh) return false;
    id_=id;
    phase_=Phase::mapping;
    const SubmissionWindow window{nowUs(),Runlist::budgetUs};
    ScheduleReadback data{};
    RunlistCommand encoded{};
    if (!mapping_.acquire(id_,block_) || !block_.valid(id_) || !mapping_.current(id_,block_) ||
        !timely(window) || !device_.inspect(id_,data) || !timely(window) ||
        !list_.encode(image_.input,image_.base,image_.layout,image_.workspace,image_.length,
                      data.before,data.after,data.page,data.bytes,encoded)) return false;
    // No stale PUT may become visible when the scheduler first sees this channel.
    if (!mapping_.current(id_,block_) || block_.words[gpGet/4] || block_.words[gpPut/4] ||
        !timely(window)) return false;
    phase_=Phase::attempted;
    if (!drive(false,window)) return false;
    phase_=Phase::online;
    out=block_;
    return true;
}

bool ScheduledEngine::current(const Binding &id,const UserdBlock &b) const {
#ifdef ORCHARD_RESIDENT_WINDOW
    // A cursor can advance before the engine faults. Latch the first
    // failure; never stop or release a queue after losing its identity.
    if (lost_ || phase_!=Phase::online || !(id_==id) || !b.valid(id) ||
        b.words!=block_.words || b.ticket!=block_.ticket) return false;
    lost_=!mapping_.current(id_,block_) || !image_.watch.resident(id_) ||
          !mapping_.current(id_,block_);
    return !lost_;
#else
    return phase_==Phase::online && id_==id && b.valid(id) && b.words==block_.words &&
        b.ticket==block_.ticket && mapping_.current(id_,block_);
#endif
}

bool ScheduledEngine::drainDeviceWrites(const Binding &id,const UserdBlock &b) {
    return current(id,b) && mapping_.drainDeviceWrites(id_,block_) && current(id,b);
}

bool ScheduledEngine::revoke(const Binding &id) {
    if (!(id_==id) || (phase_!=Phase::mapping && phase_!=Phase::online)) return false;
    const bool started=phase_==Phase::online;
#ifdef ORCHARD_RESIDENT_WINDOW
    if (started && !current(id,block_)) return false;
#endif
    phase_=Phase::stopping;
    if (started && !drive(true,{nowUs(),Runlist::budgetUs})) return false;
    if (!mapping_.revoke(id_)) return false;
    phase_=Phase::stopped;
    block_={};
    return true;
}

void ScheduledEngine::isolate(const Binding &id) {
    if (!(id_==id) || phase_==Phase::isolated || phase_==Phase::stopped) return;
    phase_=Phase::isolated;
    mapping_.isolate(id_);
}

bool ScheduledEngine::resetConfirmed(const Binding &id) const {
    return phase_==Phase::isolated && id_==id && mapping_.resetConfirmed(id_);
}
}
