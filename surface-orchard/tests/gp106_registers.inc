// SPDX-License-Identifier: MIT
// Exercise the real register port against RAM alongside the existing FIFO
// model. Compare both entire pages, not just the intended writes.
struct Registers final : channel::SchedulerPort,channel::FifoOwner {
    static constexpr unsigned words=page/sizeof(uint32_t);
    static constexpr unsigned list=0x270/4, preempt=0x634/4;
    static constexpr uint32_t sentinel=0x3121;
#ifdef ORCHARD_UPLOAD_PORT
    uint32_t *regs=windowtest::bar[1], *slots=windowtest::ap.slot;
    bool pin(const channel::TrainingPins &pins) override { return wire().pin(pins); }
#else
    alignas(page) uint32_t regs[words]{},slots[words]{};
#endif
    uint32_t want[words]{},expected[words]{};
    channel::FifoPort port;
    Device &model;
    unsigned index=0,pending=0,fault=0,failAt=0;
    mutable unsigned calls=0;
    bool half=false;
    uint32_t first=0;
    explicit Registers(Device &device):port(*this),model(device) {}
    channel::SchedulerPort &wire() { return port; }

    uint64_t nowUs() const override { return model.sim.time; }
    bool inspect(const Binding &b,channel::FifoViews &views,channel::ScheduleReadback &r) override {
        assert(model.inspect(b,r));
        if (fault>=28 && fault<=36) r.before.id=r.after.id=fault-21;
        index=(b.channel*2)%words;
        pending=0x284/4+2*r.before.id;
        for (unsigned i=0;i<words;++i) regs[i]=slots[i]=sentinel;
        regs[preempt]=regs[pending]=slots[index]=0;
#ifdef ORCHARD_RESIDENT_WINDOW
        regs[0x100/4]=0x40000000; // runlist update notification
        regs[0x59c/4]=regs[0x5a0/4]=0;
        regs[0x640/4]=0x2000|b.channel;
#endif
        slots[index+1]=0x3020; // unrelated fields; no command or active state
        std::memcpy(want,regs,page);
        std::memcpy(expected,slots,page);
        views={{regs,0x2000,page},{slots,0x800000+(b.channel*8/page)*page,page},
               b.generation,r.before.ticket};
        switch (fault) {
        case 1: ++views.generation; break;
        case 2: ++views.ticket; break;
        case 3: views.global.words=slots; break;
        case 4: views.slot.words++; break;
        case 5: views.slot.barOffset+=page; break;
        case 6: views.global.barOffset-=page; break;
        case 7: --views.global.length; break;
        case 8: ++views.slot.length; break;
        case 9: r.page=reinterpret_cast<const uint8_t *>(regs)+1; break;
        case 10: r.page=reinterpret_cast<const uint8_t *>(slots); break;
#ifdef ORCHARD_UPLOAD_PORT
        case 37: views.global.words=windowtest::ap.control; break;
        case 38: views.slot.words=windowtest::ap.cache; break;
        case 39: windowtest::ap.flip(windowtest::ap.list); break;
        case 40: windowtest::ap.flip(windowtest::ap.list+4095); break;
        case 41: r.before.offset+=page; r.after.offset=r.before.offset; break;
        case 42: ++views.ticket; r.before.ticket=r.after.ticket=views.ticket; break;
        case 43: r.before.id=r.after.id=(r.before.id+1)%channel::fifo::lists; break;
#endif
        }
        return true;
    }
    bool current(const Binding &b,const channel::FifoViews &views) const override {
        ++calls;
        model.sim.check(b);
        assert(model.sim.bound && views.slot.words==slots && views.global.words==regs);
        if (half && regs[list]==first) {
            assert(regs[list+1]==sentinel);
            if (fault==11) return false;
            if (fault==12) model.sim.time+=channel::Runlist::budgetUs;
        }
        return true;
    }
    bool drain(const Binding &,const channel::FifoViews &,bool &idle) override {
        fixture::drainChannel(slots[index+1]);
        fixture::drainChannel(expected[index+1]);
        idle=true;
        return fault!=13 || model.samples!=failAt;
    }
    bool pause(SubmissionWindow window) override {
        assert(window.open(nowUs()) && (model.next.schedule || model.next.preemption));
        return fault!=14 || model.samples!=failAt;
    }
    void compare() const {
        assert(!std::memcmp(want,regs,page) && !std::memcmp(expected,slots,page));
    }
    bool inspect(const Binding &b,channel::ScheduleReadback &r) override {
        const bool ok=wire().inspect(b,r);
        assert(ok==(!fault || (fault>10 && fault<28)));
        if (fault>=28 && fault<=36) assert(!calls && !model.samples && !model.writes);
        compare();
        return ok;
    }
    bool sample(const Binding &b,channel::ChannelReading &r) override {
        channel::ChannelReading ref{};
        assert(model.sample(b,ref));
        compare();
        regs[pending]=want[pending]=ref.schedule;
        regs[preempt]=want[preempt]=ref.preemption;
        if (failAt==model.samples) {
            if (fault==15) regs[pending]=want[pending]=~0u;
            if (fault==16) regs[preempt]=want[preempt]=~0u;
            if (fault==17) slots[index]=expected[index]=ref.instance^1;
            if (fault==18) slots[index+1]=expected[index+1]=~0u;
        }
        if (!wire().sample(b,r)) return false;
        assert(r.generation==ref.generation && r.ticket==ref.ticket && r.ordinal==ref.ordinal &&
               r.nowUs==ref.nowUs && r.channel==ref.channel && r.group==ref.group && r.route==ref.route &&
               r.instance==ref.instance && r.schedule==ref.schedule && r.preemption==ref.preemption &&
               r.exclusive && r.drained && r.faultFree && r.enginesIdle);
        compare();
        return true;
    }
    bool perform(const Binding &b,const channel::ChannelReading &r,channel::ChannelCommand c,
                 SubmissionWindow w) override {
        auto input=r;
        if (c.action==Action::insert || c.action==Action::remove) {
            // Neither word is a persistent readback. A repeated page
            // address must still be written for the empty commitment.
            regs[list]=want[list]=regs[list+1]=want[list+1]=sentinel;
            first=c.data;
            assert(first!=sentinel);
        }
        if (model.samples==failAt) switch (fault) {
        case 11: case 12:
            assert(c.action==Action::insert || c.action==Action::remove);
            half=true;
            break;
        case 19: ++c.offset; break;
        case 20: c.data^=1; break;
        case 21: c.tail^=1; break;
        case 22: c.mask^=1; break;
        case 23: c.action=Action::released; break;
        case 24: ++input.ordinal; break;
        case 25: ++input.nowUs; break;
        case 26: ++w.duration; break;
        case 27: model.sim.time+=w.duration; break;
        }
        if (!wire().perform(b,input,c,w)) {
            if (half) want[list]=first;
            compare();
            const auto before=calls;
            channel::ChannelReading unused{};
            assert(!wire().perform(b,r,c,w) && !wire().sample(b,unused) && before==calls);
            compare();
            return false;
        }
        assert(model.perform(b,r,c,w));
        switch (c.action) {
        case Action::bind: case Action::unbind: expected[index]=c.data; break;
        case Action::start: case Action::stop:
            expected[index+1]=(expected[index+1]&~c.mask)|c.data;
            break;
        case Action::insert: case Action::remove: want[list]=c.data; want[list+1]=c.tail; break;
        case Action::preempt: want[preempt]=c.data; break;
        case Action::wait: break;
        default: assert(false);
        }
        compare();
        return true;
    }
};
