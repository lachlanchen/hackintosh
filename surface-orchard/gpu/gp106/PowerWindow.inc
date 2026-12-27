// SPDX-License-Identifier: MIT
// Status-only alternative to BoardWindow. One four-page window, no
// firmware mappings, no reset, polling, or service-visible raw registers.
bool BoardWindow::take(Device device,Lease lease,pmu::Status &out) {
    if (__atomic_exchange_n(&used,true,__ATOMIC_ACQ_REL) || !lease.valid())
        return audit.fail("ownership");
    Source source{device};
#ifdef ORCHARD_PMU_FENCED
#ifdef ORCHARD_POWER_VISIT
    auto &timeLeft=device.budget;
#else
    WindowBudget timeLeft(&audit);
#endif
    auto current=[&]() {
        const auto state=source.state(lease.generation,lease.base,lease.command,timeLeft);
        if (!timeLeft()) return false;
#else
    uint64_t start=0;
    clock_get_uptime(&start);
    uint64_t prior=start;
    auto current=[&]() {
        const auto state=source.state(lease.generation,lease.base);
        uint64_t now=0,elapsed=0;
        clock_get_uptime(&now);
        if (now<prior) return audit.fail("clock-reversed");
        prior=now;
        absolutetime_to_nanoseconds(now-start,&elapsed);
        if (elapsed>=250000000) return audit.fail("deadline");
#endif
        if (!state.card || state.power || state.command!=lease.command)
            return audit.fail("device-state");
        return __atomic_load_n(&device.epoch,__ATOMIC_ACQUIRE)==lease.generation ||
               audit.fail("power-generation");
    };
    pmu::Status sample{};
    auto inspect=[&]() {
        audit.step("identity");
        if (!current()) return false;
        const auto id=source.identity();
        if (!id.valid(lease.base) || !current()) return audit.fail("mapping");
        auto identified=[&]() {
            return (current() && Probe::load(id.words)==0x136000a1 && current()) ||
                   audit.fail("identity");
        };
        if (!identified()) return false;
        audit.step("inventory");
#ifdef ORCHARD_PMU_FENCED
        if (!current()) return false;
#endif
        const auto top=source.table();
        if (!top.valid(lease.base+0x22000) || top.words==id.words || !identified())
            return audit.fail("mapping");
        const auto status=top.words+0x40c/4;
        const uint32_t marker=Probe::load(status);
        auto cold=[&]() {
            return (identified() && Probe::load(status)==marker && current()) ||
                   audit.fail("marker-changed");
        };
        if ((marker&2) || !pmu::detail::readable(marker) || !cold())
            return audit.fail("not-cold");
        audit.step("shadow");
#ifdef ORCHARD_PMU_FENCED
        if (!current()) return false;
#endif
        const auto xve=source.control();
        if (!xve.valid(lease.base+0x88000) || xve.words==id.words || xve.words==top.words)
            return audit.fail("mapping");
        auto intact=[&]() {
            return (cold() && Probe::load(xve.words+0x50/4)==0 && current()) ||
                   audit.fail("shadow");
        };
        if (!intact()) return false;
        audit.step("power-controller");
#ifdef ORCHARD_PMU_FENCED
        if (!current()) return false;
#endif
        const auto power=source.power();
        if (!power.valid(lease.base+pmu::page) || power.words==id.words ||
            power.words==top.words || power.words==xve.words) return audit.fail("mapping");
#ifdef ORCHARD_POWER_VISIT
        // diagnose is synchronous with no external calls between fields.
        // Reuse the preceding full post-check, but still check the lease
        // and PCI state again immediately before each register read.
        bool checked=false;
#endif
        auto read=[&](pmu::Field field,uint32_t &word) {
#ifdef ORCHARD_POWER_VISIT
            if (checked ? !current() : !intact()) return false;
            checked=true;
#else
            if (!intact()) return false;
#endif
            word=Probe::load(power.words+uint32_t(field)/4);
            return intact();
        };
        return pmu::diagnose(read,sample) || audit.fail("power-sample");
    };
    const bool ok=inspect();
    audit.step("release");
    if (!audit.drop(source.release()) || !ok || !current()) return false;
    audit.step("status-observed");
    out=sample;
    return true;
}
