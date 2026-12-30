// SPDX-License-Identifier: MIT
#pragma once
#ifndef ORCHARD_TRAINING_WINDOW
#error "Isolated GP106 scheduler only"
#endif
#include "QueueWindow.hpp"
#include "ScheduledEngine.hpp"

namespace orchard::pascal::frame::acr {
// One off-stack owner, one serialized worker. The device, mapping and
// QueueWindow outlive this object, including during isolation. No submit
// or address arguments cross the interface. One turn per event or poll.
template<class Words>
class TrainingWindow final : private QueueWindow<Words>::Consumer
#ifdef ORCHARD_RESIDENT_WINDOW
    , private channel::EngineWatch
#endif
{
    using Window=QueueWindow<Words>;
    using Ready=typename Window::Ready;
    using Turn=firmware::sec2boot::ControllerTurn;
public:
    enum class State { fresh, running, retired, isolated, reset };
#ifdef ORCHARD_DEVICE_WINDOW
    explicit TrainingWindow(Window &window):window_(window) {}
#else
    TrainingWindow(Window &window,channel::EngineOwner &mapping,channel::SchedulerPort &device)
        : window_(window),mapping_(mapping),device_(device) {}
#endif
    TrainingWindow(const TrainingWindow &)=delete;
    TrainingWindow &operator=(const TrainingWindow &)=delete;
    ~TrainingWindow() {
        if (session_) session_->~Session();
    }
    [[nodiscard]] bool begin(const Backing &);
    [[nodiscard]] bool step();
    [[nodiscard]] bool cancel();
    [[nodiscard]] bool releaseAfterReset();
    State state() const { return state_; }
    TrainingRun::Result result() const {
        return session_ ? session_->run.result() : TrainingRun::Result::pending;
    }
    unsigned verifiedSteps() const { return session_ ? session_->run.verifiedSteps() : 0; }
    bool passed() const {
        return state_==State::retired && session_ && session_->run.passed() && verifiedSteps()==steps;
    }
private:
#ifdef ORCHARD_RESIDENT_WINDOW
    bool resident(const channel::Binding &id) override {
        return busy_ && state_==State::running && session_ && window_.resident(backing_,id);
    }
#endif
    // These constructors capture queue identity. Construct in-place only
    // when the saved context and its published mappings are immutable.
    struct Session {
#ifdef ORCHARD_DEVICE_WINDOW
        typename Window::Ports ports;
        channel::UserdWindow mapping;
        channel::FifoPort device;
#endif
        channel::ScheduledEngine engine;
        channel::UserdPort port;
        channel::QueueControl control;
        TrainingRun run;
        static void *operator new(size_t,void *p) noexcept { return p; }
#ifdef ORCHARD_DEVICE_WINDOW
        Session(const Ready &v,TrainingWindow &self)
            : ports(self.window_,self.backing_),mapping(ports,v.arena,v.grant,v.input),device(ports),
              engine(v.queue,v.arena,v.grant,{v.input,v.base,v.layout,v.workspace,v.length,self},mapping,device),
#elif defined(ORCHARD_RESIDENT_WINDOW)
        Session(const Ready &v,channel::EngineOwner &mapping,channel::SchedulerPort &device,
                channel::EngineWatch &watch)
            : engine(v.queue,v.arena,v.grant,{v.input,v.base,v.layout,v.workspace,v.length,watch},mapping,device),
#else
        Session(const Ready &v,channel::EngineOwner &mapping,channel::SchedulerPort &device)
            : engine(v.queue,v.arena,v.grant,{v.input,v.base,v.layout,v.workspace,v.length},mapping,device),
#endif
              port(v.queue,engine),control(v.queue,port),run(control) {}
    };
    Window &window_;
#ifndef ORCHARD_DEVICE_WINDOW
    channel::EngineOwner &mapping_;
    channel::SchedulerPort &device_;
#endif
    Backing backing_{};
    State state_=State::fresh;
    bool busy_=false;
    alignas(Session) uint8_t storage_[sizeof(Session)];
    Session *session_=nullptr;
    bool accept(const Ready &v) override {
        if (!busy_ || session_ || state_!=State::fresh || &v.queue!=&window_.queue_ ||
            !v.queue.backing() || v.queue.backing()->rootIOVA()) return false;
#ifdef ORCHARD_UPLOAD_PORT
        const auto &t=window_.transfer_;
        const auto &a=t.views;
        channel::TrainingPins pins{a.selector,window_.graphics_.fifoPage(),a.slot,a.data.words,t.userd,t.list,
                                   a.generation,a.ticket,v.grant.channel,window_.graphics_.fifoRoute(),{}};
        static_assert(sizeof(pins.entry)==sizeof(v.base.runlist));
        __builtin_memcpy(pins.entry,v.base.runlist,sizeof(pins.entry));
#ifdef ORCHARD_DEVICE_WINDOW
        if (a.generation!=v.grant.generation || a.ticket!=v.grant.ticket || !pins.sane()) return false;
        session_=new (storage_) Session(v,*this);
        return static_cast<channel::EngineOwner &>(session_->mapping).pin(pins) &&
               static_cast<channel::SchedulerPort &>(session_->device).pin(pins);
#else
        if (a.generation!=v.grant.generation || a.ticket!=v.grant.ticket ||
            !pins.sane() || !mapping_.pin(pins) || !device_.pin(pins)) return false;
#endif
#endif
#ifndef ORCHARD_DEVICE_WINDOW
#ifdef ORCHARD_RESIDENT_WINDOW
        session_=new (storage_) Session(v,mapping_,device_,*this);
#else
        session_=new (storage_) Session(v,mapping_,device_);
#endif
        return true;
#endif
    }
    bool isolate() {
        state_=State::isolated;
        if (session_) session_->control.quarantine();
        return false;
    }
    bool advance(bool);
};

template<class Words>
bool TrainingWindow<Words>::begin(const Backing &b) {
    Turn turn(busy_);
    if (!turn || state_!=State::fresh) return false;
    backing_=b;
    if (!window_.deliver(backing_,*this) || !session_) return isolate();
    state_=State::running;
    return advance(false);
}

template<class Words>
bool TrainingWindow<Words>::advance(bool stop) {
    auto &run=session_->run;
    if (!window_.advanceRun(backing_,run,stop)) return isolate();
    if (run.state()==TrainingRun::State::finished) {
        if (!window_.retire(backing_)) return isolate();
        state_=State::retired;
    }
    return true;
}

template<class Words>
bool TrainingWindow<Words>::step() {
    Turn turn(busy_);
    return turn && state_==State::running && advance(false);
}

template<class Words>
bool TrainingWindow<Words>::cancel() {
    Turn turn(busy_);
    return turn && state_==State::running && advance(true);
}

template<class Words>
bool TrainingWindow<Words>::releaseAfterReset() {
    Turn turn(busy_);
    if (!turn || state_!=State::isolated || !session_ ||
        session_->control.releaseAfterReset()!=kIOReturnSuccess) return false;
    // Reset ended the mapping lifetime, not a verified run. A stale
    // firmware unload must not be sent to the new device generation.
    state_=State::reset;
    return true;
}
}
