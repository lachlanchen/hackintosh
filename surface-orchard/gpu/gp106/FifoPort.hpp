// SPDX-License-Identifier: MIT
#pragma once
#include "ScheduledEngine.hpp"

namespace orchard::pascal::channel {
// The exclusive owner supplies exactly two pinned, uncached BAR0 pages.
// These are not GPU virtual addresses or pointers accepted from user space.
struct FifoPage {
    volatile uint32_t *words;
    uint64_t barOffset, length;

    bool exact(uint64_t offset) const {
        const auto start=reinterpret_cast<uintptr_t>(words);
        return start && !(start%page) && start<=~uintptr_t(0)-page &&
               length==page && barOffset==offset;
    }
};
struct FifoViews {
    FifoPage global, slot;
    uint64_t generation, ticket;
};

// Serialized worker only. Own the global scheduler and preemption unit, not
// just one runlist. The owner pins the mappings and the snapshot through
// retirement or independent reset. No callback may re-enter the port.
class FifoOwner {
public:
    virtual uint64_t nowUs() const = 0;
    virtual bool inspect(const Binding &, FifoViews &, ScheduleReadback &) = 0;
    // Validate physical pages, exclusive ownership, power and engine health.
    virtual bool current(const Binding &,const FifoViews &) const = 0;
    // Drain previous posted writes before observing any new state.
    virtual bool drain(const Binding &,const FifoViews &,bool &enginesIdle) = 0;
    virtual bool pause(SubmissionWindow) = 0;
protected:
    ~FifoOwner() = default;
};

// Not linked to a boot profile. The page owner is supplied only by tests.
class FifoPort final : public SchedulerPort {
public:
    explicit FifoPort(FifoOwner &owner):owner_(owner) {}
    FifoPort(const FifoPort &)=delete;
    FifoPort &operator=(const FifoPort &)=delete;
private:
    bool inspect(const Binding &,ScheduleReadback &) override;
    bool sample(const Binding &,ChannelReading &) override;
    bool perform(const Binding &,const ChannelReading &,ChannelCommand,SubmissionWindow) override;
    bool current();
    bool timely(SubmissionWindow);
    bool fail() { failed_=true; return false; }
    FifoOwner &owner_;
    Binding id_{};
    FifoViews views_{};
    ChannelReading last_{};
    uint64_t time_=0;
    uint32_t route_=0, listPage_=0;
    Action next_=Action::refused;
    bool outstanding_=false, failed_=false;
};
}
