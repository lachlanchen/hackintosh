// SPDX-License-Identifier: MIT
// Include after the mapped-board model, in the same host-only fixture.
enum class DriverFault {
    none, client, wrongDevice, wrongMapper, ownerID, endpointID, mapperID, aliasID,
    retiredDomain, otherDomain, lead, reset, token, initialPower, initialCommand, wrongBAR, noTag, overrun,
    refused, busyAfter, lostAfter, badMapper, badPhysical, swappedBAR,
    contestedOn, ignoredOn, poweredOff, epoch, revoked,
    overlap, storage, readback, invalidRoute, deny, noGrant, otherGrant,
    removed, changed, newEntry, revokedDomain, newParent, dma, data, late, badReset, busOn, busOff,
    contestedOff, ignoredOff, sleepOff, movedOff, movedClose, count
};

struct Authority final : Scheduler {
    Fixture &f;
    Model &model;
    DriverFault fault;
    unsigned opens=0,closes=0,decodes=0,approvals=0;
    Provider *driver=nullptr;
    orchard::DomainLease<IOMapper> *domain=nullptr;
    Authority(Fixture &f,Model &m,DriverFault fault):f(f),model(m),fault(fault) {}

    bool openingPin=false;
    bool pinned(unsigned n) const {
        n+=openingPin;
        const unsigned extra=domain && domain->live() && fault!=DriverFault::otherDomain;
        return f.owner.refs==n && f.pci.refs==n && f.mapper.refs==n+extra && f.pci.bar.refs==n;
    }
    bool lifetime(unsigned op) {
        auto &p=f.pci;
        assert(pinned(1) && !bus.allocations && !bus.commands && !bus.controls.commands);
        if (op==0) {
            assert(!opens++ && !closes && !decodes && !p.client && !model.lead);
            if (fault==DriverFault::busyAfter) p.command|=4;
            if (fault==DriverFault::lostAfter) ++f.owner.entry;
            return fault!=DriverFault::refused;
        }
        if (op==3) {
            assert(opens==1 && !closes++ && !p.client);
            if (fault==DriverFault::movedClose) p.command^=0x400;
            return true;
        }
        const bool on=op==1;
        assert(op<=2 && p.client==&f.owner && !(p.command&4));
        assert(++decodes==op && bool(p.command&2)!=on && !closes);
        const auto n=unsigned(fault)-unsigned(on ? DriverFault::contestedOn : DriverFault::contestedOff);
        if (n!=1) p.command^=2;
        if (n==2) p.power=3;
        if (n==3) ++f.epoch;
        if (on && n==4) model.ready=0;
        return n ? !on : on;
    }
    bool approve(const Placement &plan) override {
        auto &p=f.pci;
        assert(!approvals++ && driver && pinned(1) && !closes && decodes==1 && !model.lead);
        const bool host=model.id.target==channel::Target::coherent;
        assert(p.client==&f.owner && p.bar.calls==22 && !(p.command&4));
        assert(bus.allocations==int(host) && bus.commands==int(host) && bus.controls.commands==int(host));
        for (const auto &m:p.bar.pages) assert(m.acquired==m.unmapped && m.acquired==m.released);
        assert(plan.generation==f.epoch && plan.ticket==f.ticket && plan.system.any()==host &&
               (host?plan.system.instance:plan.slots.instanceVram)==model.id.instance &&
               plan.slots.channel==model.id.channel);
        if (host) assert(plan.system.valid() && plan.system.userd==model.id.userd &&
                         plan.system.list==plan.runlist && !plan.slots.instanceVram &&
                         !plan.slots.userdPoolVram && !plan.slots.vramBytes);
        assert(driver->releaseAfterReset()==Exit::busy && driver->run(*this,1,8).provider==Exit::busy);
        if (fault==DriverFault::deny) return false;
        p.bar.surveying=false;
        p.bar.calls=0;
        if (fault!=DriverFault::noGrant) model.lead=f.ticket+(fault==DriverFault::otherGrant);
        if (fault==DriverFault::removed) f.owner.active=false;
        if (fault==DriverFault::changed) p.parent=nullptr;
        if (fault==DriverFault::newEntry) ++p.entry;
        if (fault==DriverFault::revokedDomain) domain->retire();
        if (fault==DriverFault::newParent) ++f.mapper.entry;
        if (fault==DriverFault::dma) {
            if (host) bus.controls.shiftSegment=1;
            else bus.failPublish=true;
        }
        if (fault==DriverFault::data) bus.changeRead=host?5:4;
        model.plan=plan;
        p.model=&model;
        p.event=[](void *h,bool drain) { return static_cast<Model *>(h)->event(drain); };
        p.leadEvent=[](void *h,bool on) { return static_cast<Model *>(h)->changeLead(on); };
        return true;
    }
};

template<class T,class Call,class Busy>
T compete(Call call,Busy busy) {
    std::atomic<unsigned> ready{0};
    auto enter=[&]() {
        ++ready;
        while (ready.load()!=2) std::this_thread::yield();
        return call();
    };
    T other{};
    std::thread rival([&] { other=enter(); });
    auto first=enter();
    rival.join();
    assert(busy(other)!=busy(first));
    return busy(first) ? other : first;
}

void checkProvider(DriverFault fault,bool buffered,unsigned channelId,bool privateMapper,bool host=false) {
    using F=DriverFault;
    Fixture f(buffered);
    setupSurvey(f);
    auto &pci=f.pci;
    pci.command=buffered ? 0x400 : 0;
    pci.client=nullptr;
    f.owner.entry=21;
    pci.entry=22;
    f.mapper.entry=privateMapper ? 0 : 23;
    IOMapper other;
    other.entry=f.mapper.entry;
    orchard::DomainLease<IOMapper> domain;
    assert(domain.acquire(fault==F::otherDomain ? other : f.mapper));
    if (fault==F::retiredDomain) domain.retire();
    Origin ids{f.owner.entry,pci.entry,f.mapper.entry,domain};
    auto &g=f.grant;
    g.channel=channelId;
    g.extent={buffered ? 0x100100000ull : 0x4f0000ull,0x210000};
    Pool pool{f.epoch,f.ticket,g.extent,0,{}};
    alignas(page) uint64_t ready=f.ticket;
    uint64_t reset=0,lead=0;
    alignas(page) Readbacks copies{};
    Board b(f,Fault::none,copies);
    Lease lease(b,MapFault::none,2);
    Binding id{f.epoch,bus.first+2*root*page,bus.first+2*ring*page,g.extent.offset,
               g.extent.offset+page+channelId*512,channelId,g.group,g.runQueue,f.tag};
    if (host) {
        id.instance=bus.controls.first;
        id.userd=id.instance+8192;
        id.group=g.group=0;
        id.target=channel::Target::coherent;
    }
    auto kind=SessionFault::none;
    if (fault==F::late) kind=SessionFault::lostLead;
    if (fault==F::badReset) kind=SessionFault::resetDMA;
    if (fault==F::busOn) kind=SessionFault::contestedOn;
    if (fault==F::busOff) kind=SessionFault::ignoredOff;
    Model hw{kind,lease,ready,reset,lead,id,{}};
    Authority scheduler(f,hw,fault);
    scheduler.domain=&domain;
    pci.driver=&scheduler;
    pci.lifetime=[](void *p,unsigned op) { return static_cast<Authority *>(p)->lifetime(op); };
    delays=0;
    board_clock::step=1000;
    board_clock::back=board_clock::calls=0;
    Allocation a{f.device,f.hold,{g.channel,g.group,g.runQueue},pci.bar.base,
                 uint16_t(pci.command|6),f.index,ready,reset,lead};
    switch (fault) {
    case F::client: pci.client=&f.owner; break;
    case F::wrongDevice: ++pci.revision; break;
    case F::wrongMapper: f.mapper.active=false; break;
    case F::ownerID: ids.service=0; break;
    case F::endpointID: ++ids.endpoint; break;
    case F::mapperID: ++ids.mapper; break;
    case F::aliasID: ids.mapper=f.mapper.entry=pci.entry; break;
    case F::lead: lead=f.ticket; break;
    case F::reset: reset=f.ticket; break;
    case F::token: ++f.ticket; break;
    case F::initialPower: pci.power=3; break;
    case F::initialCommand: pci.command|=2; break;
    case F::wrongBAR: a.base+=0x1000000; break;
    case F::badMapper: f.mapper.page*=2; break;
    case F::badPhysical: pci.bar.shift=page; break;
    case F::swappedBAR: pci.alternate=&replacement; break;
    case F::invalidRoute: pci.bar.pages[5].words[2]=511; break;
    default: break;
    }
    alignas(page) Provider driver=host ?
        Provider(ids,a,HostGrant{pool.generation,pool.ticket},pci.bar,f.dma,copies) :
        Provider(ids,a,pool,pci.bar,f.dma,copies);
    scheduler.driver=&driver;
    auto pageOf=[](const void *p) { return reinterpret_cast<uintptr_t>(p)&~uintptr_t(page-1); };
    auto &alias=pci.bar.pages[1].alias;
    if (fault==F::overlap) alias=pageOf(&driver);
    if (fault==F::storage) alias=pageOf(&f.dma);
    if (fault==F::readback) alias=pageOf(&copies);
    assert(driver.releaseAfterReset()==Exit::busy);
    const auto previous=fault==F::overrun ? UINT64_MAX : 53;
    const auto tag=fault==F::noTag ? UINT32_MAX : f.tag;
    const auto r=compete<Result>([&] { return driver.run(scheduler,previous,tag); },
                                 [](Result r) { return r.provider==Exit::busy; });
    assert(driver.run(scheduler,previous,tag).provider==Exit::busy);
    if (host && channelId) {
        assert(!r.copied() && !scheduler.opens && !scheduler.approvals && !bus.bytes && !bus.controls.bytes &&
               r.provider==Exit::refused);
        domain.retire();
        return;
    }
    assert(r.copied()==(fault==F::none));
    assert(scheduler.opens==unsigned(fault==F::none || fault>=F::refused));
    if (fault==F::none || fault==F::data) {
        assert(hw.switches==2 && b.transferred && lease.commits==7 && b.release(id));
        assert(r.provider==Exit::restored && scheduler.decodes==2 && scheduler.approvals==1);
        assert(r.job.transfer==(fault==F::none ? Outcome::copied : Outcome::mismatch));
        assert(pci.command==(buffered ? 0x400u : 0u));
        if (host) assert(pci.bar.calls==6 && !b.changes && bus.controls.detaches==1);
    }
    if (fault>=F::client && fault<=F::refused) assert(r.provider==Exit::refused);
    if (fault>=F::client && fault<=F::swappedBAR)
        assert(!scheduler.decodes && !pci.bar.calls);
    if (fault>=F::client && fault<=F::invalidRoute) assert(!scheduler.approvals);
    if (fault>=F::client && fault<=F::dma) assert(!hw.switches && !b.transferred);
    if (fault==F::movedClose) assert(r.provider==Exit::failed && r.job.complete());
    const bool isolated=(fault>=F::contestedOn && fault<=F::epoch) ||
        (fault>=F::removed && fault<=F::newParent) || (fault>=F::late && fault<=F::movedOff);
    assert(isolated==(r.provider==Exit::isolated));
    if (isolated) {
        if (host && r.job.transfer==Outcome::isolated)
            assert(bus.controls.bytes && bus.bytes && !bus.controls.detaches);
        else if (host) assert(!bus.controls.bytes && !bus.bytes);
        assert(!scheduler.closes && scheduler.pinned(1) && pci.client==&f.owner);
        assert(driver.releaseAfterReset()==Exit::isolated);
        const auto decodes=scheduler.decodes;
        reset=g.ticket;
        assert(driver.releaseAfterReset()==Exit::isolated);
        lead=ready=f.ready=f.ticket=0;
        f.epoch=g.generation+1;
        ++reset;
        assert(driver.releaseAfterReset()==Exit::isolated && scheduler.pinned(1));
        --reset;
        // Only the model simulates a reset. A subsequent power epoch
        // must not receive a config write from the retiring provider.
        pci.event=nullptr;
        pci.command=0x400;
        const auto end=compete<Exit>([&] { return driver.releaseAfterReset(); },
                                     [](Exit s) { return s==Exit::busy; });
        assert(end==(fault==F::badReset ? Exit::failed : Exit::retired));
        assert(pci.command==0x400 && scheduler.decodes==decodes);
    }
    assert(driver.releaseAfterReset()==Exit::busy && scheduler.pinned(0));
    domain.retire();
    assert(!f.mapper.refs && !other.refs);
    assert(scheduler.closes==unsigned(fault==F::none || fault>F::refused));
    assert(!bus.allocations && !bus.commands && !bus.bytes);
    assert(!bus.controls.bytes && !bus.controls.commands &&
           bus.controls.detaches==bus.controls.releases && bus.controls.detaches<=1);
    for (const auto &m:pci.bar.pages) assert(m.acquired==m.unmapped && m.acquired==m.released);
}

void providerTests() {
    for (bool privateMapper:{false,true}) for (bool buffered:{false,true}) {
        checkProvider(DriverFault::none,buffered,1,privateMapper,true);
        for (unsigned i=0;i<unsigned(DriverFault::count);++i)
            checkProvider(static_cast<DriverFault>(i),buffered,0,privateMapper,true);
        for (unsigned ch:{0,512,4095}) checkProvider(DriverFault::none,buffered,ch,privateMapper);
        for (unsigned i=1;i<unsigned(DriverFault::count);++i)
            checkProvider(static_cast<DriverFault>(i),buffered,512,privateMapper);
    }
    std::printf("GP106 provider: 12 VRAM and 4 host lifetimes, %u faults with competing workers. Simulated IOKit only.\n",
                8*(unsigned(DriverFault::count)-1)+4);
}
