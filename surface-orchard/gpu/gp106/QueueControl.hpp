// SPDX-License-Identifier: MIT
#pragma once
#include "QueueBacking.hpp"
#include "TrainingRun.hpp"

namespace orchard::pascal::channel {
// No hardware implementation. A future owner must retain the queue and
// channel, own the matching VRAM reservation and serialize every operation.
class QueuePort {
public:
    virtual uint64_t monotonicUs() const = 0;
    virtual bool bind(const Binding &) = 0;
    // Check context ownership, faults and device generation on every call.
    virtual bool readCursor(const Binding &, unsigned offset, uint32_t &word) const = 0;
    // Device-specific ordering and a posted-write drain are mandatory.
    // An ambiguous result is a failure, never permission to write twice.
    // Recheck the window after any device preparation, before updating PUT.
    virtual bool publish(const Binding &, unsigned offset, uint32_t before, uint32_t after,
                         SubmissionWindow window) = 0;
    virtual bool stopAndInvalidate(const Binding &) = 0;
    virtual void quarantine(const Binding &) = 0;
    virtual bool independentlyReset(const Binding &) const = 0;
protected:
    ~QueuePort() = default;
};

// One claim, no wrap or slot reuse. The immutable ring has SET_OBJECT at
// index zero followed by the 24 step entries. Only GPPut may be advanced.
class QueueControl final : public TrainingChannel {
public:
    QueueControl(QueueBacking &queue, QueuePort &port);
    QueueControl(const QueueControl &) = delete;
    QueueControl &operator=(const QueueControl &) = delete;

    uint64_t monotonicUs() const override { return port_.monotonicUs(); }
    TrainingMemory &backing() override { return queue_.training_; }
    bool claimFreshBacking() override;
    bool bindVerifiedContext(uint64_t root) override;
    bool healthy(uint64_t root) const override;
    bool submitOne(FifoEntry entry, SubmissionWindow window) override;
    bool fetched() const override;
    bool quiesceAndUnbind() override;
    void quarantine() override;
    IOReturn releaseBacking() override;
    IOReturn releaseAfterReset();
private:
    enum class State { fresh, held, binding, bound, stopped, quarantined, spent };
    bool owns() const;
    QueueBacking &queue_;
    QueuePort &port_;
    const uint64_t serial_;
    const Binding id_;
    State state_=State::fresh;
    mutable uint32_t fetched_=0;
    uint32_t published_=0;
    mutable bool fault_=false;
};
}
