// SPDX-License-Identifier: MIT
// Borrow the upload fixture's one changing PRAMIN aperture. No separate
// USERD page is initialized here: the scheduler sees what the upload left.
struct WindowRam final : channel::WindowProvider {
    static constexpr unsigned reg=windowtest::ap.index;
    uint32_t *control=windowtest::ap.control;
    Port &sim;
    frame::Grant grant;
    unsigned switches=0,drains=0,fault=0;
    WindowRam(Port &p,frame::Grant g):sim(p),grant(g) {}
    uint64_t nowUs() const override { return sim.time; }
    bool reserve(const Binding &id,channel::WindowPages &views) override {
        auto &ap=windowtest::ap;
        assert(sim.bind(id) && !ap.active && ap.userd==id.userd);
        auto *data=ap.window+((ap.userd&(channel::pramin::span-page))/4);
        views={{control,0x1000,page},{data,channel::pramin::aperturePage(id.userd),page},
               id.generation,grant.ticket};
        sim.userd=reinterpret_cast<uint8_t *>(data)+(id.userd%page);
        if (fault==1) views.data.words+=page/4;
        if (fault==2) views.selector.words=ap.slot;
        return true;
    }
    bool current(const Binding &id,const channel::WindowPages &) const override {
        sim.check(id);
        windowtest::ap.map();
        return sim.bound;
    }
    bool drain(const Binding &id,const channel::WindowPages &,bool stopped) override {
        sim.check(id);
        auto &ap=windowtest::ap;
        if (stopped) {
            assert(++switches<=2 && (!ap.active)==(switches==1));
            ap.drained=true;
        } else {
            assert(switches==1 && sim.get()==sim.put() && sim.put()==(drains ? drains+1 : 0));
            ++drains;
        }
        return true;
    }
    bool release(const Binding &id) override {
        assert(!control[reg] && !windowtest::ap.active);
        sim.badStop=fault==25;
        return sim.stopAndInvalidate(id);
    }
    void isolate(const Binding &id) override { sim.quarantine(id); }
    bool resetConfirmed(const Binding &id) const override { return sim.independentlyReset(id); }
    void compare() const {
        auto &ap=windowtest::ap;
        // Only the hardware GET and software PUT words change on retirement.
        auto expected=ap.expected;
        const size_t offset=ap.userd-ap.low;
        std::memcpy(expected.data()+offset+channel::gpGet,ap.at(ap.userd+channel::gpGet),4);
        std::memcpy(expected.data()+offset+channel::gpPut,ap.at(ap.userd+channel::gpPut),4);
        assert(!ap.active && ap.ram==expected);
    }
};
