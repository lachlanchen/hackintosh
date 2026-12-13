#pragma once
#include "TrainingMemory.hpp"
#include "StepLaunch.hpp"

namespace orchard::pascal {

// Relative duration avoids overflow near the end of the monotonic clock.
struct SubmissionWindow {
    uint64_t started, duration;
    bool open(uint64_t now) const {
        return now >= started && now - started < duration;
    }
};

// A future, qualified compute channel must own the backing for its whole
// lifetime. None of these methods may wait indefinitely or call back into a run.
class TrainingChannel {
public:
    virtual uint64_t monotonicUs() const = 0;
    virtual TrainingMemory &backing() = 0;
    // Consume the exclusive claim on fresh, prepared but unpublished backing.
    virtual bool claimFreshBacking() = 0;
    virtual bool bindVerifiedContext(uint64_t root) = 0;
    virtual bool healthy(uint64_t root) const = 0;
    virtual bool submitOne(FifoEntry entry, SubmissionWindow window) = 0;
    // A consumed FIFO entry still needs its independently verified release.
    virtual bool fetched() const = 0;
    // Stop submissions, drain outstanding work, unbind and invalidate translations.
    virtual bool quiesceAndUnbind() = 0;
    virtual IOReturn releaseBacking() = 0;
    // Retain channel and backing together until independent recovery, never reuse.
    virtual void quarantine() = 0;
protected:
    ~TrainingChannel() = default;
};

// Single owner on a sleepable worker. Advance once per event or timed poll.
// No wait loop, automatic retry, implicit teardown or user-accessible commands.
class TrainingRun {
public:
    enum class State { initial, ready, waiting, finished };
    enum class Result { pending, weightsVerified, cancelled, busy, initialImage, binding, channelFault,
                        submission, stale, readback, timeout, clockFault };
    enum class Release { pending, unclaimed, released, mappingFailed, quarantined };
    static constexpr uint64_t stepUs = 150000, totalUs = 5000000;
    static constexpr unsigned maxPolls = 2048;

    explicit TrainingRun(TrainingChannel &channel) : channel_(channel), memory_(channel.backing()) {}
    ~TrainingRun();
    TrainingRun(const TrainingRun &) = delete;
    TrainingRun &operator=(const TrainingRun &) = delete;

    void advance();
    void cancel();
    State state() const { return state_; }
    Result result() const { return result_; }
    Release release() const { return release_; }
    unsigned verifiedSteps() const { return index_; }
    bool passed() const { return result_ == Result::weightsVerified && release_ == Release::released; }
private:
    bool withinBudget();
    bool check();
    void finish(Result result);
    TrainingChannel &channel_;
    TrainingMemory &memory_;
    uint64_t root_ = 0, began_ = 0, last_ = 0, sent_ = 0;
    unsigned index_ = 0, polls_ = 0;
    bool claimed_ = false;
    State state_ = State::initial;
    Result result_ = Result::pending;
    Release release_ = Release::pending;
};
}
