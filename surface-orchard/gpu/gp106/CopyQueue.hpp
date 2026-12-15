// SPDX-License-Identifier: MIT
#pragma once
#include "CopyMemory.hpp"
#include "ScheduledEngine.hpp"

namespace orchard::pascal::copy {
struct Controls {
    const uint8_t (&instance)[page], (&userd)[channel::userdBytes], (&runlist)[16];
};
struct InstanceReadback {
    uint64_t generation, ticket, offset;
    const uint8_t *bytes;
    size_t length;
};

// One continuously held framebuffer reservation. Stage may touch only the
// three fixed control regions. Preserve separate readbacks until revoke.
// No mapping or even partial stage may be released on an ambiguous stop.
class Owner : public channel::EngineOwner {
public:
    virtual bool stage(const channel::Binding &,const Placement &,Controls,SubmissionWindow,InstanceReadback &)=0;
    virtual bool beforePut(const channel::Binding &,const channel::UserdBlock &,SubmissionWindow)=0;
    // A consumed GPFIFO entry is not proof that the copy engine finished.
    // Must also check the dedicated engine, faults, and posted writes.
    virtual bool awaitIdle(const channel::Binding &,const route::Lane &,SubmissionWindow)=0;
protected:
    ~Owner()=default;
};

enum class Outcome { refused, isolated, mismatch, copied };

// No instance of this class exists on a boot path. Only the host test
// supplies a framebuffer owner. Serialize all calls, including teardown.
class Queue final : private channel::ChannelSteps {
public:
    Queue(Memory &m,Hold hold,Owner &o,channel::SchedulerPort &fifo)
        :memory_(m),hold_(hold),owner_(o),fifo_(fifo) {}
    Queue(const Queue &)=delete;
    Queue &operator=(const Queue &)=delete;
    Outcome run();
    bool releaseAfterReset();
private:
    bool timely(SubmissionWindow);
    bool active(SubmissionWindow);
    bool start(SubmissionWindow);
    bool check(const InstanceReadback &,const channel::ScheduleReadback &) const;
    bool drive(bool retiring,SubmissionWindow);
    bool transfer(SubmissionWindow);
    Outcome isolate();
    Memory &memory_;
    Hold hold_;
    Owner &owner_;
    channel::SchedulerPort &fifo_;
    channel::Binding id_{};
    channel::UserdBlock block_{};
    uint64_t last_=0;
    bool used_=false, isolated_=false;
};
}
