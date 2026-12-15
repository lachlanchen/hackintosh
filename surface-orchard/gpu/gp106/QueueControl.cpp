// SPDX-License-Identifier: MIT
#include "QueueControl.hpp"

namespace orchard::pascal::channel {
static_assert(steps+1 < entries && gpGet+4==gpPut && gpPut+4 <= userdBytes);

QueueControl::QueueControl(QueueBacking &queue, QueuePort &port)
    :queue_(queue),port_(port),serial_(queue.serial_),id_(queue.identity_) {}

bool QueueControl::owns() const {
    return state_!=State::fresh && state_!=State::spent && queue_.training_.claimed_ &&
           serial_==queue_.serial_;
}

bool QueueControl::claimFreshBacking() {
    if (state_!=State::fresh || queue_.training_.claimed_ || !serial_ || serial_!=queue_.serial_ ||
        !id_.root || !queue_.backing() || backing().rootIOVA() || queue_.verified()) return false;
    queue_.training_.claimed_=true;
    state_=State::held;
    return true;
}

bool QueueControl::bindVerifiedContext(uint64_t root) {
    if (state_!=State::held || !owns() || id_.root!=root ||
        queue_.checkQueue(root)!=kIOReturnSuccess) return false;
    state_=State::binding;
    if (!port_.bind(id_)) return false;
    state_=State::bound;
    return healthy(root);
}

bool QueueControl::healthy(uint64_t root) const {
    if (state_!=State::bound || !owns() || fault_ || !queue_.ready()) return false;
    uint32_t before=0,get=0,after=0;
    if (root!=id_.root || queue_.training_.rootIOVA()!=root ||
        !port_.readCursor(id_,gpPut,before) || before!=published_ ||
        !port_.readCursor(id_,gpGet,get) || get>published_ || get<fetched_ ||
        !port_.readCursor(id_,gpPut,after) || after!=before) {
        fault_=true;
        return false;
    }
    fetched_=get;
    return true;
}

bool QueueControl::fetched() const {
    return state_==State::bound && owns() && !fault_ && published_ && fetched_==published_;
}

bool QueueControl::submitOne(FifoEntry entry, SubmissionWindow window) {
    const unsigned index=published_ ? published_-1 : 0;
    FifoEntry expected{};
    if (state_!=State::bound || !owns() || fault_) return false;
    if (index>=steps || index!=queue_.verified() || !fifoEntry(vm::arena,index,expected) ||
        expected.lo!=entry.lo || expected.hi!=entry.hi ||
        queue_.checkQueue(id_.root)!=kIOReturnSuccess || !healthy(id_.root) ||
        fetched_!=published_) {
        fault_=true;
        return false;
    }

    // Publish the bind and first launch together, then exactly one launch
    // per verified step. The port must also enforce device-side ordering.
    const uint32_t next=index+2;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    if (window.duration > TrainingRun::stepUs || !window.open(monotonicUs()) ||
        !port_.publish(id_,gpPut,published_,next,window)) {
        fault_=true;
        return false;
    }
    published_=next;
    return healthy(id_.root);
}

bool QueueControl::quiesceAndUnbind() {
    if (!owns()) return false;
    if (state_==State::held) {
        if (queue_.pinned()) {
            quarantine();
            return false;
        }
        state_=State::stopped; // rejected before port_.bind(); never allow a later bind
        return true;
    }
    if (state_!=State::binding && state_!=State::bound) return false;
    if (!port_.stopAndInvalidate(id_) || queue_.pinned()) {
        quarantine();
        return false;
    }
    state_=State::stopped;
    return true;
}

void QueueControl::quarantine() {
    if (!owns() || state_==State::quarantined) return;
    state_=State::quarantined;
    queue_.dispatch_=QueueBacking::Dispatch::isolated;
    port_.quarantine(id_);
}

IOReturn QueueControl::releaseBacking() {
    if (!owns() || queue_.pinned() || (state_!=State::held && state_!=State::stopped))
        return kIOReturnNotReady;
    state_=State::spent;
    queue_.training_.claimed_=false;
    return queue_.discard();
}

IOReturn QueueControl::releaseAfterReset() {
    if (state_!=State::quarantined || !owns() || !port_.independentlyReset(id_))
        return kIOReturnNotReady;
    queue_.dispatch_=QueueBacking::Dispatch::idle;
    state_=State::stopped;
    return releaseBacking();
}
}
