#include "TrainingRun.hpp"
#include "TrainingVM.hpp"

namespace orchard::pascal {

TrainingRun::~TrainingRun() {
    // An abandoned owner cannot infer that work stopped. No unmap from a destructor.
    if (claimed_ && state_ != State::finished) channel_.quarantine();
}

void TrainingRun::finish(Result status) {
    state_ = State::finished;
    result_ = status;
    if (!claimed_) {
        release_ = Release::unclaimed;
        return;
    }
    // A failed bind or submit may still have reached the device.
    if (root_ && !channel_.quiesceAndUnbind()) {
        release_ = Release::quarantined;
        channel_.quarantine();
        return;
    }
    release_ = channel_.releaseBacking() == kIOReturnSuccess ? Release::released : Release::mappingFailed;
}

void TrainingRun::cancel() {
    if (state_ != State::finished) finish(Result::cancelled);
}

bool TrainingRun::withinBudget() {
    const uint64_t now = channel_.monotonicUs();
    if (now < last_) finish(Result::clockFault);
    else if (now - began_ >= totalUs ||
             (state_ == State::waiting && now - sent_ >= stepUs)) finish(Result::timeout);
    else {
        last_ = now;
        return true;
    }
    return false;
}

bool TrainingRun::check() {
    if (!withinBudget()) return false;
    if (memory_.rootIOVA() != root_ || !channel_.healthy(root_)) {
        finish(Result::channelFault);
        return false;
    }
    // Reading the channel cursors can consume the remaining step budget.
    return withinBudget();
}

void TrainingRun::advance() {
    if (state_ == State::finished) return;
    if (state_ == State::initial) {
        if (!channel_.claimFreshBacking()) return finish(Result::busy);
        claimed_ = true;
        began_ = last_ = channel_.monotonicUs();
        if (memory_.checkInitialImage() != kIOReturnSuccess || !(root_ = memory_.rootIOVA()))
            return finish(Result::initialImage);
        if (!channel_.bindVerifiedContext(root_)) return finish(Result::binding);
        state_ = State::ready;
        check();
        return;
    }
    if (!check()) return;
    if (state_ == State::waiting && !channel_.fetched()) {
        if (++polls_ >= maxPolls) finish(Result::timeout);
        return;
    }
    TrainingMemory::Sample sample{};
    const IOReturn rc = memory_.readStep(index_, sample);
    if ((rc != kIOReturnNotReady && rc != kIOReturnSuccess) || !memory_.rootIOVA())
        return finish(Result::readback);
    if (!check()) return;
    if (state_ == State::ready) {
        if (rc != kIOReturnNotReady) return finish(Result::stale);
        FifoEntry entry{};
        if (!fifoEntry(vm::arena, index_, entry)) return finish(Result::submission);
        polls_ = 0;
        sent_ = last_;
        state_ = State::waiting;
        const auto remaining = totalUs - (sent_ - began_);
        if (!channel_.submitOne(entry, {sent_, remaining < stepUs ? remaining : stepUs})) {
            if (withinBudget()) finish(Result::submission);
            return;
        }
        check();
        return;
    }
    if (rc == kIOReturnNotReady) {
        if (++polls_ >= maxPolls) finish(Result::timeout);
        return;
    }
    // readStep checked all 32 coefficient bits and every release word.
    if (++index_ == steps) return finish(Result::weightsVerified);
    state_ = State::ready;
}
}
