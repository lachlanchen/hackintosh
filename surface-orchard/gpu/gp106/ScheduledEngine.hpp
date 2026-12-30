// SPDX-License-Identifier: MIT
#pragma once
#include "Runlist.hpp"
#include "UserdPort.hpp"

namespace orchard::pascal::channel {
#ifdef ORCHARD_RESIDENT_WINDOW
class EngineWatch {
public:
    virtual bool resident(const Binding &)=0;
protected:
    ~EngineWatch()=default;
};
#endif
// Serialized owner only. The page is a separate readback pinned between
// two idle observations, never the staging image or a caller's BAR offset.
struct ScheduleImage {
    const gr::Input &input;
    const Image &base;
    const gr::Overlay &layout;
    const uint8_t *workspace;
    size_t length;
#ifdef ORCHARD_RESIDENT_WINDOW
    EngineWatch &watch;
#endif
};
struct ScheduleReadback {
    RunlistReading before, after;
    const uint8_t *page;
    size_t bytes;
};

class SchedulerPort {
public:
#ifdef ORCHARD_UPLOAD_PORT
    virtual bool pin(const TrainingPins &) { return false; }
#endif
    virtual bool inspect(const Binding &, ScheduleReadback &) = 0;
    virtual bool sample(const Binding &, ChannelReading &) = 0;
    // Exactly one operation after the supplied drained observation. The
    // device must recheck exclusive ownership and the window at commit.
    // A wait consumes no write. No callback may re-enter the channel.
    virtual bool perform(const Binding &, const ChannelReading &, ChannelCommand, SubmissionWindow) = 0;
protected:
    ~SchedulerPort() = default;
};

// The subordinate owner pins USERD and the device lease only. It may not
// start, stop or select a channel. This owner drives both FIFO transitions.
class ScheduledEngine final : public EngineOwner {
public:
    ScheduledEngine(QueueBacking &, const frame::Arena &, frame::Grant, ScheduleImage,
                    EngineOwner &mapping, SchedulerPort &device);
    ScheduledEngine(const ScheduledEngine &) = delete;
    ScheduledEngine &operator=(const ScheduledEngine &) = delete;
private:
    uint64_t nowUs() const override { return mapping_.nowUs(); }
    bool acquire(const Binding &, UserdBlock &) override;
    bool current(const Binding &, const UserdBlock &) const override;
    bool drainDeviceWrites(const Binding &, const UserdBlock &) override;
    bool revoke(const Binding &) override;
    void isolate(const Binding &) override;
    bool resetConfirmed(const Binding &) const override;
    bool drive(bool retiring, SubmissionWindow);
    bool timely(SubmissionWindow);

    enum class Phase { fresh, mapping, attempted, online, stopping, stopped, isolated };
    Runlist list_;
    const ScheduleImage image_;
    EngineOwner &mapping_;
    SchedulerPort &device_;
    Binding id_{};
    UserdBlock block_{};
    Phase phase_=Phase::fresh;
    uint64_t last_=0;
#ifdef ORCHARD_RESIDENT_WINDOW
    mutable bool lost_=false;
#endif
};
}
