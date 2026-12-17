// SPDX-License-Identifier: MIT
// The two pages below are host RAM. The fixture emulates neither PCI
// posting nor the hardware effect of changing the global BAR0 window.
struct WindowRam final : channel::WindowProvider {
    static constexpr unsigned words=page/4, reg=0x700/4;
    static constexpr uint32_t reserved=0x56a53baa;
    alignas(page) uint32_t control[words],data[words];
    Port &sim;
    const uint64_t ticket;
    unsigned fault,drains=0,switches=0;
    mutable unsigned checks=0;
    uint32_t selected=0;
    unsigned first=0;
    WindowRam(Port &p,frame::Grant g,unsigned f=0):sim(p),ticket(g.ticket),fault(f) {}
    uint64_t nowUs() const override { return sim.time; }
    bool reserve(const Binding &id,channel::WindowPages &views) override {
        assert(sim.bind(id));
        for (unsigned i=0;i<words;++i) control[i]=data[i]=reserved;
        control[reg]=0;
        const auto start=id.userd/0x100000*0x100000;
        selected=uint32_t(start/0x10000);
        assert(selected && !(selected&15) && selected<0x1000000);
        first=(id.userd%page)/4;
        assert(first+128<=words);
        sim.userd=reinterpret_cast<uint8_t *>(data+first);
        std::memset(sim.userd,0,512);
        const uint64_t expected=0x700000+(id.userd-start)/4096*4096;
#ifdef ORCHARD_GR_ORACLE
        uint32_t trace[4]{};
        reference_window(sim.in.slots.userdPoolVram,id.channel,trace);
        assert(trace[0]==0x1000+4*reg && trace[1]==selected);
        assert(trace[2]==expected+4*first+channel::gpPut);
        assert(trace[3]==expected+4*first+channel::gpGet);
#endif
        views={{control,0x1000,page},{data,expected,page},id.generation,ticket};
        switch (fault) {
        case 1: return false;
        case 2: ++views.generation; break;
        case 3: ++views.ticket; break;
        case 4: views.selector.words=nullptr; break;
        case 5: views.data.words++; break;
        case 6: ++views.selector.length; break;
        case 7: --views.data.length; break;
        case 8: views.selector.barOffset=0; break;
        case 9: views.data.barOffset+=page; break;
        case 10: views.data.words=control; break;
        case 11: sim.time+=channel::Runlist::budgetUs; break;
        case 12: control[reg]=~0u; break;
        case 13: control[reg]=1u<<24; break;
        case 14: control[reg]=selected; break;
        }
        return true;
    }
    bool current(const Binding &id,const channel::WindowPages &views) const override {
        sim.check(id);
        assert(sim.bound && views.selector.words==control && views.data.words==data);
        ++checks;
        if (fault==15 && !switches) return false;
        if (fault==16 && control[reg]==selected) return false;
        if (fault==17 && control[reg]==selected) sim.time+=channel::Runlist::budgetUs;
        if (fault==18 && switches==2 && !control[reg]) return false;
        return true;
    }
    bool drain(const Binding &id,const channel::WindowPages &,bool stopped) override {
        sim.check(id);
        if (stopped) {
            assert(++switches<=2 && control[reg]==(switches==1 ? 0 : selected));
            if (fault==19 || (fault==20 && switches==2)) return false;
            if (fault==21 && switches==2) sim.time+=channel::Runlist::budgetUs;
            if (fault==22 && switches==2) control[reg]=reserved;
        } else {
            assert(switches==1 && control[reg]==selected && sim.get()==sim.put());
            assert(sim.put()==(drains ? drains+1 : 0));
            ++drains;
            if (fault==23) return false;
            if (fault==24) control[reg]=0;
        }
        return true;
    }
    bool release(const Binding &id) override {
        assert(!control[reg]);
        sim.badStop=fault==25;
        return sim.stopAndInvalidate(id);
    }
    void isolate(const Binding &id) override { sim.quarantine(id); }
    bool resetConfirmed(const Binding &id) const override { return sim.independentlyReset(id); }
    void compare() const {
        for (unsigned i=0;i<words;++i) {
            if (i!=reg) assert(control[i]==reserved);
            if (i<first || i>=first+128) assert(data[i]==reserved);
            else if (i!=first+0x88/4 && i!=first+0x8c/4) assert(!data[i]);
        }
    }
};

static unsigned windowFaults=0;
static void checkWindows(const frame::Arena &arena,frame::Grant grant,const gr::Input &in) {
    const Binding id{in.generation,in.maps.training[vm::root],in.maps.fifoIOVA,
        in.slots.instanceVram,in.slots.userdPoolVram+512*in.slots.channel,
        in.slots.channel,in.slots.group,in.slots.runQueue,in.tag};
    for (unsigned fault=0;fault<12;++fault) {
        auto other=id;
        auto lease=grant;
        switch (fault) {
        case 0: ++other.generation; break;
        case 1: other.root+=page; break;
        case 2: other.fifo+=page; break;
        case 3: other.instance+=page; break;
        case 4: other.userd+=512; break;
        case 5: other.userd+=1ULL<<32; break;
        case 6: ++other.channel; break;
        case 7: ++other.group; break;
        case 8: other.runQueue^=1; break;
        case 9: ++other.tag; break;
        case 10: ++lease.ticket; break;
        case 11: --lease.extent.bytes; break;
        }
        Port port(in);
        WindowRam ram(port,grant);
        channel::UserdWindow access(ram,arena,lease,in);
        channel::EngineOwner &owner=access;
        UserdBlock view{};
        assert(!owner.acquire(other,view) && owner.revoke(other));
        assert(!owner.acquire(id,view) && !view.words && !port.bound && !port.stops && !ram.checks);
        ++windowFaults;
    }
    for (unsigned fault=1;fault<=27;++fault) {
        Port port(in);
        WindowRam ram(port,grant,fault);
        channel::UserdWindow access(ram,arena,grant,in);
        channel::EngineOwner &owner=access;
        UserdBlock view{};
        const bool acquired=owner.acquire(id,view);
        const bool expected=fault==18 || (fault>=20 && fault<=27);
        assert(acquired==expected);
        if (acquired) {
            assert(view.valid(id) && view.words==ram.data+ram.first && view.ticket==grant.ticket);
            assert(owner.current(id,view));
            UserdBlock bad=view;
            ++bad.ticket;
            assert(!owner.current(id,bad));
            bad=view;
            bad.words=ram.control;
            assert(!owner.current(id,bad));
            if (fault==23 || fault==24) assert(!owner.drainDeviceWrites(id,view));
            if (fault==26) ram.control[WindowRam::reg]=WindowRam::reserved;
            if (fault==27) ram.control[WindowRam::reg]=0;
        } else assert(!view.words);
        assert(!owner.acquire(id,view));
        const bool safe=fault<=11;
        assert(owner.revoke(id)==safe);
        const auto before=ram.control[WindowRam::reg];
        assert(!owner.revoke(id) && !owner.current(id,view));
        if (safe) {
            assert(!ram.switches && !ram.checks && !before && !port.bound);
        } else {
            owner.isolate(id);
            owner.isolate(id);
            assert(port.holds==1 && !owner.resetConfirmed(id));
            port.reset=true;
            assert(owner.resetConfirmed(id));
            if (fault==12) assert(before==~0u);
            if (fault==13) assert(before==1u<<24);
            if (fault==14 || fault==16 || fault==17 || fault==20 ||
                fault==21 || fault==23) assert(before==ram.selected);
            if (fault==22 || fault==26) assert(before==WindowRam::reserved);
            if (fault==15 || fault==18 || fault==19 || fault==24 || fault==25 || fault==27)
                assert(!before);
        }
        assert(ram.control[WindowRam::reg]==before && !port.get() && !port.put());
        ram.compare();
        ++windowFaults;
    }
}
