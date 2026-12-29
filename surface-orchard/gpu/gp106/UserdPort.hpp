// SPDX-License-Identifier: MIT
#pragma once
#include "QueueControl.hpp"
#ifdef ORCHARD_UPLOAD_PORT
#include "TrainingPins.hpp"
#endif

namespace orchard::pascal::channel {

// A single uncached, coherent CPU mapping of the owner's reserved USERD
// block. This is not a BAR offset, an IOVA, or a user-supplied pointer.
struct UserdBlock {
    volatile uint32_t *words;
    uint64_t length, vram, generation, ticket;
    bool valid(const Binding &id) const {
        const auto base=reinterpret_cast<uintptr_t>(words);
        return base && !(base&(userdBytes-1)) && base<=~uintptr_t(0)-userdBytes &&
               length==userdBytes && vram==id.userd && ticket && generation==id.generation;
    }
};

// An exclusive engine owner must pin the same mapping, channel, VRAM and
// power state until a successful revoke or independent reset. No callback
// may re-enter the port. Even a failed acquire requires a confirmed stop.
class EngineOwner {
public:
    virtual uint64_t nowUs() const = 0;
#ifdef ORCHARD_UPLOAD_PORT
    virtual bool pin(const TrainingPins &) { return false; }
#endif
    virtual bool acquire(const Binding &, UserdBlock &) = 0;
    virtual bool current(const Binding &, const UserdBlock &) const = 0;
    virtual bool drainDeviceWrites(const Binding &, const UserdBlock &) = 0;
    virtual bool revoke(const Binding &) = 0;
    virtual void isolate(const Binding &) = 0;
    virtual bool resetConfirmed(const Binding &) const = 0;
protected:
    ~EngineOwner() = default;
};

// Single use on an owner's serialized worker. No allocation, BAR mapping,
// power operations, public driver entry point or caller-controlled stores.
class UserdPort final : public QueuePort {
public:
    UserdPort(QueueBacking &, EngineOwner &);
    UserdPort(const UserdPort &) = delete;
    UserdPort &operator=(const UserdPort &) = delete;

private:
    uint64_t monotonicUs() const override;
    bool bind(const Binding &) override;
    bool readCursor(const Binding &, unsigned, uint32_t &) const override;
    bool publish(const Binding &, unsigned, uint32_t, uint32_t, SubmissionWindow) override;
    bool stopAndInvalidate(const Binding &) override;
    void quarantine(const Binding &) override;
    bool independentlyReset(const Binding &) const override;

    enum class State { fresh, acquiring, live, stopping, isolated, released };
    bool matches(const Binding &) const;
    bool active() const;
    bool reject() const { failed_=true; return false; }
    QueueBacking &queue_;
    EngineOwner &engine_;
    const Binding id_;
    const uint64_t serial_;
    State state_=State::fresh;
    UserdBlock block_{};
    uint32_t put_=0;
    mutable bool failed_=false;
};
}
