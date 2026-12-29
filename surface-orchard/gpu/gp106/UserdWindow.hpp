// SPDX-License-Identifier: MIT
#pragma once
#include "FifoPort.hpp"

namespace orchard::pascal::channel {
// The BAR0 window selector affects the whole GPU, not just this channel.
// The provider must pin two uncached physical BAR0 pages and exclude every
// other PRAMIN user, including power transitions, through return or reset.
struct WindowPages {
    FifoPage selector, data;
    uint64_t generation, ticket;
};

class WindowProvider {
public:
    virtual uint64_t nowUs() const = 0;
    virtual bool reserve(const Binding &,WindowPages &) = 0;
    virtual bool current(const Binding &,const WindowPages &) const = 0;
    // Synchronize GPU and CPU access, including posted writes and caches.
    // Before switching the window the channel must be inactive as well.
    virtual bool drain(const Binding &,const WindowPages &,bool requireStopped) = 0;
    // Includes partial reservations. A false return requires isolation.
    virtual bool release(const Binding &) = 0;
    virtual void isolate(const Binding &) = 0;
    virtual bool resetConfirmed(const Binding &) const = 0;
protected:
    ~WindowProvider() = default;
};

// One fixed, device-local USERD block only. This does not map physical
// pages or implement an arbitrary memory transport. Use under ScheduledEngine.
class UserdWindow final : public EngineOwner {
public:
    UserdWindow(WindowProvider &,const frame::Arena &,frame::Grant,const gr::Input &);
    UserdWindow(const UserdWindow &) = delete;
    UserdWindow &operator=(const UserdWindow &) = delete;
private:
    uint64_t nowUs() const override { return owner_.nowUs(); }
    bool acquire(const Binding &,UserdBlock &) override;
    bool current(const Binding &,const UserdBlock &) const override;
    bool drainDeviceWrites(const Binding &,const UserdBlock &) override;
    bool revoke(const Binding &) override;
    void isolate(const Binding &) override;
    bool resetConfirmed(const Binding &) const override;

#ifdef ORCHARD_UPLOAD_PORT
    TrainingPins pins_{};
    bool pin(const TrainingPins &) override;
#endif
    bool matches(const Binding &) const;
    bool selected(uint32_t) const;
    bool change(uint32_t before,uint32_t after,SubmissionWindow);
    bool fail() const { lost_=true; return false; }
    enum class State { fresh, rejected, reserving, mapped, closed, isolated };
    WindowProvider &owner_;
    const frame::Arena &arena_;
    const frame::Grant grant_;
    const gr::Input &in_;
    Binding id_{};
    WindowPages pages_{};
    UserdBlock block_{};
    State state_=State::fresh;
    mutable bool lost_=false;
};
}
