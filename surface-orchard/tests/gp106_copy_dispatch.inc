// SPDX-License-Identifier: MIT
// The fixture supplies PCI and DMA behavior, not the scheduler decision.
enum class DispatchFault {
    none, oldJob, wrongTicket, wrongWord, wrongInstance, range, multiple, zeroMask,
    missingInterrupt, multipleFaults, channelCount, noTime, staleStart,
#ifdef ORCHARD_COLD_COPY
    beforeReady, taken, betweenWill, incomplete, masked, enabledMsi, changedPcie, deadline, closed,
    differentOwner, changedLoop, onLoop, inGate, revokedTicket, revokedProducer, reopened,
#endif
    postDomain, postService, postEndpoint, postEpoch, postOrdinal, postBase, postZero, postFuture,
    postBoot, postSize, postMarker, postMc, postPb, postFirst, postLast,
    wrongEngine, wrongRunList, wrongQueue, wrongMask, shortTable, wrongInterrupt, wrongFault,
    sharedInterrupt, sharedReset, sharedFault, wideFault, unmarkedInterrupt, unmarkedFault,
    sharedQueue, disabledCopy, disabledQueue,
    stalePlan, staleLead, rewindPlan, rewindLead,
#ifdef ORCHARD_COLD_COPY
    msiOnLead, msiOnDrain, msiOnRelease, retireOnLead, retireOnDrain, retireOnRelease,
    ignoreDecode, ignoreLead, ignoreRelease, ignoreClose,
    expiredOnDecode, expiredOnRestore, duplicateOnDecode, duplicateOnRestore,
    statusOnDecode, statusOnRestore,
#endif
    barAlias, lost, replaced, otherParent, otherService, retired, earlyWill, earlyOther,
    openWill, decodeWill, leadWill, runningWill, releaseWill, closeWill,
    lateAck, failedAck, duplicate, detach, wrongSource, end
};

// A notice has a different lifetime from the DMA reservation. An
// acknowledgement is allowed only after release and PCI close, and never
// from the callback itself.
struct DispatchPower {
    using F=DispatchFault;
    F fault;
    Authority &life;
#ifdef ORCHARD_COLD_COPY
    ColdTicket &permit;
    void retire() { permit.revoke(); }
#else
    HostDispatch &permit;
    void retire() { permit.invalidate(); }
#endif
    unsigned calls=0,acks=0;
    bool inside=false;
#ifdef ORCHARD_COLD_COPY
    unsigned writes=0;
    static void command(IOPCIDevice &pci,uint16_t value) {
        // A narrow configuration write has no success return. Model a
        // silently ignored write independently at each of the four edges.
        auto &p=*static_cast<DispatchPower *>(pci.powerContext);
        const auto attempt=p.writes++;
        // A rejected route can close decode without ever owning DMA.
        const auto n=(attempt==1 && !value) ? 3u : attempt;
        constexpr unsigned path[]={0,2,6,2,0};
        assert(n<4 && pci.command==path[n] && value==path[n+1] && pci.client==&p.life.f.owner);
        p.life.opens=1;
        if (unsigned(p.fault)==unsigned(F::ignoreDecode)+n) return;
        if (n==0 || n==3) pci.lifetime(pci.driver,n ? 2 : 1);
        else pci.leadEvent(pci.model,n==1);
    }
#endif

    static void notice(void *ctx,unsigned stage) {
        auto &p=*static_cast<DispatchPower *>(ctx);
#ifdef ORCHARD_COLD_COPY
        if ((p.fault==F::msiOnLead && stage==4) || (p.fault==F::msiOnDrain && stage==5) ||
            (p.fault==F::msiOnRelease && stage==6)) p.life.f.pci.capabilities[0x6a/2]|=1;
        if ((p.fault==F::retireOnLead && stage==4) || (p.fault==F::retireOnDrain && stage==5) ||
            (p.fault==F::retireOnRelease && stage==6)) p.retire();
        if (p.fault>=F::expiredOnDecode && p.fault<=F::statusOnRestore &&
            stage==1+(unsigned(p.fault)-unsigned(F::expiredOnDecode))%2) {
            auto &pci=p.life.f.pci;
            if (p.fault>=F::statusOnDecode) pci.status|=0x8000;
            else {
                assert(!p.calls++ && p.permit.willChange(&pci)==orchard::PowerDrain::waitUs);
                if (p.fault>=F::duplicateOnDecode) assert(!p.permit.willChange(&pci));
                else board_clock::origin+=orchard::PowerDrain::sendNs;
            }
        }
#endif
        if (p.fault<F::openWill || p.calls) return;
        const unsigned point=p.fault==F::openWill ? 0 : p.fault==F::decodeWill ? 1 :
            p.fault==F::leadWill ? 4 : p.fault==F::runningWill ? 5 :
            p.fault==F::releaseWill ? 6 : 3;
        if (stage!=point) return;
        auto &f=p.life.f;
        p.inside=true;
        ++p.calls;
        if (p.fault==F::wrongSource) assert(!p.permit.willChange(&f.owner));
        else {
            assert(p.permit.willChange(&f.pci)==orchard::PowerDrain::waitUs);
            if (p.fault==F::lateAck) board_clock::step=orchard::PowerDrain::sendNs;
            if (p.fault==F::duplicate) assert(!p.permit.willChange(&f.pci));
            if (p.fault==F::detach) p.retire();
        }
        p.inside=false;
    }
    static int ack(void *ctx,IOService *owner) {
        auto &p=*static_cast<DispatchPower *>(ctx);
        assert(!p.inside && p.calls==1 && owner==&p.life.f.owner && !p.acks++);
        assert(p.life.opens==1 && p.life.closes==1 && p.life.pinned(0));
        assert(!bus.allocations && !bus.commands && !bus.controls.commands && !p.life.model.lead);
        return p.fault==F::failedAck ? 1 : kIOReturnSuccess;
    }
};

#ifdef ORCHARD_COLD_JOB
void checkDispatch(DispatchFault fault,bool privateMapper,bool buffered,
                   job_fixture::Case which=job_fixture::Case::separate,
                   job_fixture::Opening opening=job_fixture::Opening::prior) {
    using Case=job_fixture::Case;
    using Opening=job_fixture::Opening;
#else
void checkDispatch(DispatchFault fault,bool privateMapper,bool buffered) {
#endif
    using F=DispatchFault;
#ifdef ORCHARD_COLD_COPY
    Fixture f(buffered,71);
#else
    Fixture f(buffered);
    setupSurvey(f);
#endif
    auto &pci=f.pci;
#ifdef ORCHARD_COLD_COPY
    pci.command=0;
#else
    pci.command=buffered ? 0x400 : 0;
#endif
    pci.client=nullptr;
    f.owner.entry=21;
    pci.entry=22;
    f.mapper.entry=privateMapper ? 0 : 23;
    orchard::DomainLease<IOMapper> domain;
    assert(domain.acquire(f.mapper));
#ifdef ORCHARD_COLD_COPY
    ColdTicket ticket(pci,f.owner);
    ColdFixture input{pci,f.owner,f.mapper,f.epoch,domain,ticket,f.evidence,fault==F::incomplete};
    auto take=[](ColdFixture &cold) {
        uint64_t lead=0;
        HostDispatch early({}, {},cold.ticket,lead,cold.pci,cold.owner);
    };
    if (fault==F::beforeReady) input.during=take;
    input.revokePower=fault==F::revokedProducer;
#ifdef ORCHARD_COLD_JOB
    if (which==Case::separate)
#endif
        prepareCold(input);
    if (fault==F::betweenWill) {
        assert(ticket.active() && ticket.willChange(&pci)==orchard::PowerDrain::waitUs);
        assert(!ticket.active() && !ticket.willChange(&pci));
    }
    if (fault==F::taken) take(input);
    IOService competitor;
    IOWorkLoop otherLoop;
    setupSurvey(f);
    for (unsigned i:{1,4}) pci.bar.pages[i].words[0x40c/4]=0x102;
    switch (fault) {
    case F::masked: pci.command=0x400; break;
    case F::enabledMsi: pci.capabilities[0x6a/2]|=1; break;
    case F::changedPcie: pci.capabilities[0x82/2]|=0x100; break;
    case F::deadline: board_clock::origin+=channel::Runlist::budgetUs*1000; break;
    case F::closed: pci.client=nullptr; break;
    case F::differentOwner: pci.client=&competitor; break;
    case F::changedLoop: f.owner.loop=&otherLoop; break;
    case F::onLoop: input.loop.on=true; break;
    case F::inGate: input.loop.own=true; break;
    case F::revokedTicket: ticket.revoke(); break;
    case F::postMarker: for (unsigned i:{1,4}) pci.bar.pages[i].words[0x40c/4]^=4; break;
    case F::postLast: surveyTable(f)[63]^=1; break;
    default: break;
    }
#endif
    Origin ids{f.owner.entry,pci.entry,f.mapper.entry,domain};
    uint64_t ready=f.ticket,reset=0,lead=0,other=0;
    Readbacks copies{};
    Board b(f,Fault::none,copies);
    Lease lease(b,MapFault::none,2);
    const auto base=bus.controls.first;
    const Binding id{f.epoch,bus.first+2*root*page,bus.first+2*ring*page,base,
                     base+8192,0,0,0,f.tag,channel::Target::coherent};
    const route::Lane assigned{2,1,3,3};
    const Placement expected{f.epoch,f.ticket,57,base+16384,{0,0,0,4096,0,0,0},
                             assigned,f.memory.enabled,0x200000,{base,base+8192,base+16384}};
    Model hw{fault==F::lost ? SessionFault::lostLead : SessionFault::none,
             lease,ready,reset,lead,id,expected};
    Authority life(f,hw,DriverFault::none);
    life.domain=&domain;
    pci.driver=&life;
    pci.lifetime=[](void *p,unsigned op) {
        auto &a=*static_cast<Authority *>(p);
#ifdef ORCHARD_COLD_JOB
        // Before adoption the programming side still holds the sole open.
        if (a.pinned(0)) {
            assert(!a.f.pci.client && !a.f.pci.command && !a.closes);
            if (!op) assert(!a.opens++);
            else assert(op==3 && a.opens==1 && !a.closes++);
            return true;
        }
#endif
#ifdef ORCHARD_COLD_COPY
        // The power worker already took the sole open. Count adoption,
        // and reject a second open even if the mock client went away.
        assert(op);
        a.opens=1;
#endif
        const bool result=a.lifetime(op);
        a.f.pci.notify(op);
        return result;
    };
    pci.model=&hw;
    pci.leadEvent=[](void *ctx,bool on) {
        auto &m=*static_cast<Model *>(ctx);
        auto &bar=m.lease.board.f.pci.bar;
        if (on) {
            assert(bar.surveying && bar.calls==22);
            for (const auto &p:bar.pages) assert(p.acquired==p.released && p.acquired==p.unmapped);
            bar.surveying=false;
            bar.calls=0;
        }
        const auto prior=m.changeLead(on);
        m.lease.board.f.pci.notify(on ? 4 : 6);
        return prior;
    };
    pci.event=[](void *ctx,bool drain) {
        auto &m=*static_cast<Model *>(ctx);
        const auto value=m.event(drain);
        if (drain && m.lease.board.observations==4) m.lease.board.f.pci.notify(5);
        return value;
    };
    if (fault==F::replaced) pci.event=[](void *ctx,bool drain) {
        auto &m=*static_cast<Model *>(ctx);
        const auto value=m.event(drain);
        if (drain && m.lease.board.observations==4) m.lead=m.plan.ticket+1;
        return value;
    };
    delays=0;
    Allocation a{f.device,f.hold,{},pci.bar.base,uint16_t(pci.command|6),f.index,ready,reset,lead};
    const HostGrant job{f.epoch,f.ticket};
    Provider driver(ids,a,job,pci.bar,f.dma,copies);
    auto offered=job;
    auto lane=assigned;
    uint32_t channels=4096;
    route::Domains domains{expected.engineMask,1u<<9,1u<<25};
    auto *table=surveyTable(f);
    switch (fault) {
    case F::oldJob: --offered.generation; break;
    case F::wrongTicket: ++offered.ticket; break;
    case F::wrongInstance: --lane.instance; break;
    case F::range: lane.pbdma=4; break;
    case F::multiple: ++domains.reset; break;
    case F::zeroMask: domains.reset=0; break;
    case F::missingInterrupt: domains.interrupt=0; break;
    case F::multipleFaults: ++domains.fault; break;
    case F::channelCount: --channels; break;
    case F::wrongEngine: ++lane.engine; break;
    case F::wrongRunList: --lane.list; break;
    case F::wrongQueue: --lane.pbdma; break;
    case F::wrongMask: domains.reset=4; break;
    case F::wrongInterrupt: domains.interrupt=1u<<21; break;
    case F::wrongFault: domains.fault=1u<<9; break;
    case F::sharedInterrupt: table[6]=10|(9u<<15); break;
    case F::sharedReset: table[6]=6|(21u<<9); break;
    case F::sharedFault: table[1]|=25u<<3; break;
    case F::wideFault: table[4]|=1u<<8; break;
    case F::unmarkedInterrupt: table[3]&=~8u; break;
    case F::unmarkedFault: table[4]&=~4u; break;
    case F::sharedQueue: pci.bar.pages[5].words[0x390/4+1]|=1u<<assigned.list; break;
    case F::disabledCopy:
        for (unsigned n:{0,3}) pci.bar.pages[n].words[0x200/4]&=~expected.engineMask;
        break;
    case F::disabledQueue:
        for (unsigned n:{0,3}) pci.bar.pages[n].words[0x204/4]&=~(1u<<assigned.pbdma);
        break;
    case F::shortTable: channels=2048; break;
    default: break;
    }
    constexpr auto ns=channel::Runlist::budgetUs*1000;
    board_clock::calls=0;
    board_clock::back=fault==F::noTime ? 1 : 0;
    board_clock::step=fault==F::staleStart ? ns : 1000;
    // Inject the delay only after the independent FIFO survey finishes.
    static unsigned mapped,target;
    static bool backwards;
    mapped=0;
    backwards=fault==F::rewindPlan || fault==F::rewindLead;
    target=(fault==F::stalePlan || fault==F::rewindPlan) ? 1 :
           (fault==F::staleLead || fault==F::rewindLead) ? 2 : 0;
    if (target) board_clock::mappedTime=[](uint64_t tick) -> uint64_t {
        if (bus.bytes && bus.controls.bytes && ++mapped==target)
            return backwards ? 0 : ns+1000;
        return tick;
    };
#ifdef ORCHARD_COLD_COPY
    alignas(page) HostDispatch permit(offered,{lane,channels,domains},ticket,lead,pci,f.owner);
    if (fault==F::reopened) {
        // A second open by the original owner looks identical to isOpen().
        // Exercise the provider's callbacks, not just a different pointer.
        auto lifetime=pci.lifetime;
        unsigned step=0;
        pci.driver=&step;
        pci.lifetime=[](void *p,unsigned op) {
            auto &i=*static_cast<unsigned *>(p);
            assert(i<2 && op==(i ? 0u : 3u));
            ++i;
            return true;
        };
        ticket.revoke();
        pci.close(&f.owner);
        assert(!pci.isOpen(&f.owner));
        assert(pci.open(&f.owner) && pci.isOpen(&f.owner) && step==2);
        pci.lifetime=lifetime;
        pci.driver=&life;
    }
#else
    IOPCIDevice unrelated;
    orchard::DomainLease<IOMapper> different;
    frame::AfterInit record{&domain,21,22,f.epoch,53,1000,pci.bar.base,0x136000a1,0x307,2,
                            f.memory.enabled.mc,f.memory.enabled.pb,{}};
    __builtin_memcpy(record.devices,table,sizeof(record.devices));
    switch (fault) {
    case F::postDomain: record.domain=&different; break;
    case F::postService: ++record.service; break;
    case F::postEndpoint: ++record.endpoint; break;
    case F::postEpoch: ++record.generation; break;
    case F::postOrdinal: --record.ordinal; break;
    case F::postBase: record.base^=0x1000000; break;
    case F::postZero: record.parkedNs=0; break;
    case F::postFuture: ++record.parkedNs; break;
    case F::postBoot: record.boot0^=1; break;
    case F::postSize: record.sizeWord^=0x40000000; break;
    case F::postMarker: record.posted|=4; break;
    case F::postMc: record.mc^=1; break;
    case F::postPb: record.pb^=1; break;
    case F::postFirst: record.devices[0]^=8; break;
    case F::postLast: record.devices[63]=2; break;
    default: break;
    }
    alignas(page) HostDispatch permit(offered,{lane,channels,domains},record,fault==F::wrongWord ? other : lead,
                                      fault==F::otherParent ? unrelated : pci,
                                      fault==F::otherService ? static_cast<IOService &>(pci) : f.owner);
    record={};
#endif
#ifdef ORCHARD_COLD_COPY
    DispatchPower power{fault,life,ticket};
#else
    DispatchPower power{fault,life,permit};
#endif
    pci.powerContext=&power;
    pci.powerNotice=DispatchPower::notice;
#ifdef ORCHARD_COLD_COPY
    pci.changeCommand=DispatchPower::command;
#endif
    pci.powerAnswer=DispatchPower::ack;
#ifdef ORCHARD_COLD_JOB
    if (which!=Case::separate) {
        assert(fault==F::none && !pci.command && !life.opens && !life.closes);
        if (opening==Opening::prior) assert(pci.open(&f.owner));
        else life.openingPin=true;
        auto *const method=pci.changeCommand;
        if (which>=Case::loseDecode)
            power.fault=F(unsigned(F::ignoreDecode)+unsigned(which)-unsigned(Case::loseDecode));
        job_fixture::Input request{which,ids,a,job,{lane,channels,domains},lead,f.epoch,ready,
                                   f.ready,f.ticket,reset,
                                   f.dma,copies,f.evidence,f.tag,&power,[](job_fixture::Input &x) {
            auto &p=*static_cast<DispatchPower *>(x.context);
            auto &device=p.life.f.pci;
            assert(!device.command && device.client==&p.life.f.owner && !p.writes);
            setupSurvey(p.life.f);
            for (unsigned i:{1,4}) device.bar.pages[i].words[0x40c/4]=0x102;
            device.changeCommand=DispatchPower::command;
        }};
        request.opening=opening;
        job_fixture::run(request);
        life.openingPin=false;
        if (opening>Opening::success) {
            assert(life.opens==unsigned(opening>=Opening::rejected));
            assert(life.closes==unsigned(opening==Opening::willOpen || opening==Opening::dropGrant));
            assert(!lead && !hw.switches && !b.transferred && !power.writes && !bus.allocations &&
                   !bus.commands && !bus.controls.commands && life.pinned(0));
            domain.retire();
            assert(!f.mapper.refs);
            return;
        }
        assert(life.opens==1 && life.closes<=1 && !lead && life.pinned(0));
        assert(!bus.bytes && !bus.controls.bytes && !bus.allocations &&
               !bus.commands && !bus.controls.commands);
        if (which>=Case::loseDecode) {
            assert(life.closes==1 && b.transferred==(which>=Case::loseReturn));
            assert(power.writes==1+unsigned(which)-unsigned(Case::loseDecode));
        } else if (which==Case::normal || (which>=Case::copyWill && which<=Case::newOwner)) {
            assert(life.closes==1 && hw.switches==2 && b.transferred && lease.commits==7 &&
                   b.release(id) && power.writes==4);
        } else {
            assert(!hw.switches && !b.transferred);
            const bool decode=which>=Case::auditAlias && which<=Case::replacePayload;
            assert(power.writes==(decode ? 2u : 0u));
        }
        pci.changeCommand=method;
        domain.retire();
        assert(!f.mapper.refs);
        return;
    }
#endif
    if (fault==F::retired) power.retire();
#ifdef ORCHARD_COLD_COPY
    if (fault==F::earlyWill) assert(ticket.willChange(&pci)==orchard::PowerDrain::waitUs);
#else
    if (fault==F::earlyWill) assert(!permit.willChange(&pci));
#endif
    if (fault==F::earlyOther) assert(!power.permit.willChange(nullptr));
    if (fault==F::barAlias) pci.bar.pages[1].alias=reinterpret_cast<uintptr_t>(&permit);
    auto call=[&] { return driver.runHost(permit,53,f.tag); };
    const auto result=compete<Result>(call,[](Result r){ return r.provider==Exit::busy; });
    assert(call().provider==Exit::busy && !life.approvals && !other);
    assert(result.copied()==(fault==F::none));
#ifdef ORCHARD_COLD_COPY
    assert(input.opens==1);
    if (fault==F::none) assert(power.writes==4 && !pci.command);
    if (fault>=F::expiredOnDecode && fault<=F::statusOnRestore) {
        const bool undo=(unsigned(fault)-unsigned(F::expiredOnDecode))%2;
        assert(power.writes==(undo ? 4u : 1u) && pci.command==(undo ? 0u : 2u));
        assert(result.provider==Exit::isolated && result.drain==orchard::PowerDrain::Exit::interrupted);
        assert(power.calls==unsigned(fault<F::statusOnDecode) && !power.acks);
        assert(!life.closes && life.pinned(1) && pci.client==&f.owner);
        assert(b.transferred==undo && !lead && !bus.bytes && !bus.controls.bytes);
        assert(driver.releaseAfterReset()==Exit::isolated);
        ready=f.ready=f.ticket=0;
        ++f.epoch;
        reset=job.ticket;
        pci.command=0x400;
        pci.event=nullptr;
        assert(driver.releaseAfterReset()==Exit::retired && power.writes==(undo ? 4u : 1u));
        assert(life.closes==1 && life.pinned(0) && !power.acks);
        domain.retire();
        assert(!f.mapper.refs);
        return;
    }
    if (fault>=F::ignoreDecode && fault<=F::ignoreClose) {
        const unsigned step=unsigned(fault)-unsigned(F::ignoreDecode);
        assert(power.writes==step+1 && result.provider==Exit::isolated);
        assert(result.drain==orchard::PowerDrain::Exit::interrupted && !power.acks);
        assert(life.pinned(1) && !life.closes && !lead && pci.client==&f.owner);
        assert(b.transferred==(step>=2));
        assert(bool(bus.bytes)==(step==1 || step==2));
        assert(driver.releaseAfterReset()==Exit::isolated);
        ready=f.ready=f.ticket=0;
        ++f.epoch;
        reset=job.ticket;
        pci.command=0x400;
        pci.event=nullptr;
        assert(driver.releaseAfterReset()==Exit::retired && power.writes==step+1);
        assert(life.closes==1 && life.pinned(0) && !bus.bytes && !bus.controls.bytes &&
               !bus.allocations && !bus.commands && !bus.controls.commands);
        domain.retire();
        assert(!f.mapper.refs);
        return;
    }
    if (result.provider==Exit::refused) {
        // Before adoption the programming owner still has the PCI open.
        // Retire its grant here, without sending an acknowledgement.
        assert(!power.acks && result.drain==orchard::PowerDrain::Exit::interrupted);
        if (fault==F::masked || fault==F::enabledMsi || fault==F::changedPcie) {
            assert(ticket.active() && ticket.willChange(&pci)==orchard::PowerDrain::waitUs);
            assert(!ticket.active());
        }
        ticket.revoke();
        assert(!life.opens && !life.closes && !life.decodes && !hw.switches && life.pinned(0));
        assert(pci.client==(fault==F::differentOwner ? &competitor : fault==F::closed ? nullptr : &f.owner));
        assert(!pci.bar.calls && !bus.bufferRequests && !bus.controls.bufferRequests);
    }
#endif
    if (fault==F::none) assert(bus.bufferRequests==1 && bus.controls.bufferRequests==1);
    if (fault>=F::oldJob && fault<=F::disabledQueue)
        assert(!bus.bufferRequests && !bus.controls.bufferRequests && !hw.switches);
    if (fault>=F::postBoot && fault<=F::disabledQueue) {
        assert(pci.bar.calls==6 && !pci.bar.pages[6].acquired);
        for (const auto &m:pci.bar.pages) assert(m.acquired==m.unmapped && m.acquired==m.released);
    }
    const bool early=(fault>=F::oldJob && fault<=F::postFuture) ||
                     (fault>=F::otherParent && fault<=F::earlyOther);
    assert(life.opens==unsigned(!early));
    assert(mapped==target);
    board_clock::mappedTime=nullptr;
    board_clock::step=1000;
    board_clock::back=board_clock::calls=0;
    assert(lead==(fault==F::replaced ? f.ticket+1 : 0));
    using D=orchard::PowerDrain::Exit;
    bool interrupted=false,switchedOff=fault==F::releaseWill;
#ifdef ORCHARD_COLD_COPY
    interrupted=fault>=F::msiOnLead && fault<=F::retireOnRelease;
    switchedOff=switchedOff || fault==F::msiOnRelease || fault==F::retireOnRelease;
    if (fault==F::msiOnLead || fault==F::retireOnLead) assert(!b.opened && !b.transferred);
#endif
    assert(power.calls==unsigned(fault>=F::openWill));
    const bool ack=fault==F::openWill || fault==F::decodeWill || fault==F::closeWill;
    assert(power.acks==unsigned(ack || fault==F::failedAck));
    if (ack) assert(result.drain==D::acknowledged);
#ifdef ORCHARD_COLD_COPY
    else if (fault==F::lateAck || fault==F::duplicate || fault==F::detach || fault==F::wrongSource) {
        // A close without a safe post-close PCI observation is not a
        // confirmed release. The command word must not be rewritten.
        assert(result.provider==Exit::failed && result.job.complete() && result.drain==D::interrupted);
        assert(!power.acks && !pci.client && !pci.command && power.writes==4);
        assert(life.closes==1 && life.pinned(0) && !bus.bytes && !bus.controls.bytes);
        domain.retire();
        assert(!f.mapper.refs);
        return;
    }
    else if (early) assert(result.drain==D::interrupted);
#endif
    else if (fault==F::failedAck) assert(result.drain==D::ackFailed);
    else if (fault==F::lateAck) assert(result.drain==D::expired);
    else if (interrupted || fault>=F::openWill || fault==F::lost || fault==F::replaced)
        assert(result.drain==D::interrupted);
    else assert(result.drain==D::complete);
    if (fault==F::none || fault>=F::closeWill) {
        assert(result.provider==Exit::restored && result.job.complete());
        assert(hw.switches==2 && b.transferred && lease.commits==7 && b.release(id));
    } else if (interrupted || fault==F::lost || fault==F::replaced ||
               (fault>=F::leadWill && fault<=F::releaseWill)) {
        assert(result.provider==Exit::isolated && result.job.transfer==Outcome::isolated);
        assert(hw.switches==(switchedOff ? 2u : 1u) && bus.bytes &&
               bus.controls.bytes && life.pinned(1));
        power.retire(); // A did-change is not evidence of reset.
        assert(driver.releaseAfterReset()==Exit::isolated);
        pci.event=nullptr;
        reset=job.ticket;
        ready=f.ready=f.ticket=0;
        ++f.epoch;
        pci.command=0x400;
        if (lead) assert(driver.releaseAfterReset()==Exit::isolated);
        lead=0;
        assert(driver.releaseAfterReset()==Exit::retired);
    } else {
        assert(!hw.switches && !b.opened && result.job.transfer==Outcome::refused);
        assert(result.provider==(early ? Exit::refused : Exit::restored));
    }
    assert(life.closes==life.opens && life.pinned(0));
    assert(!power.permit.willChange(&pci) && power.acks==unsigned(ack || fault==F::failedAck));
    // A fresh provider with the same credentials cannot replay a spent permit.
    if (fault==F::none) {
        Memory fresh;
        Provider retry(ids,a,job,pci.bar,fresh,copies);
        assert(retry.runHost(permit,53,f.tag).provider==Exit::refused);
#ifdef ORCHARD_COLD_COPY
        HostDispatch second(offered,{lane,channels,domains},ticket,lead,pci,f.owner);
        Provider replay(ids,a,job,pci.bar,fresh,copies);
        assert(replay.runHost(second,53,f.tag).provider==Exit::refused);
#endif
        assert(life.opens==1 && life.closes==1 && life.pinned(0) && !lead);
    }
    assert(!bus.bytes && !bus.controls.bytes && !bus.allocations && !bus.commands && !bus.controls.commands);
    domain.retire();
    assert(!f.mapper.refs);
}

#ifdef ORCHARD_COLD_COPY
template<uint16_t Before,uint16_t After>
static void checkCommandWord() {
    struct Port {
        uint16_t word;
        uint16_t before=0x10,after=0x10;
        unsigned writes=0,reads=0,status=0;
        uint16_t configRead16(unsigned offset) {
            if (offset==6) {
                assert(++status==writes+1);
                return writes ? after : before;
            }
            assert(offset==4 && ++reads<=2);
            return word;
        }
        void configWrite16(unsigned offset,uint16_t value) {
            assert(offset==4 && reads==1 && !writes++ && word==Before && value==After);
            word=value;
        }
    };
    auto allow=[] { return true; };
    for (unsigned word=0;word<=UINT16_MAX;++word) {
        Port port{uint16_t(word)};
        unsigned grants=0;
        const bool changed=changeCommand<Before,After>(port,[&] { return !grants++; },allow);
        assert(changed==(word==Before) && grants==unsigned(changed) && port.writes==grants);
        assert(port.word==(changed ? After : word) && port.reads==1+grants);
        for (bool late:{false,true}) {
            Port error{Before};
            (late ? error.after : error.before)=uint16_t(word);
            const bool ok=changeCommand<Before,After>(error,allow,allow);
            const bool quiet=(word&0x10) && !(word&0xf908);
            assert(ok==quiet && error.writes==unsigned(late || quiet));
            assert(error.status==1+error.writes && error.reads==2*error.writes);
        }
    }
    Port revoked{Before};
    assert((!changeCommand<Before,After>(revoked,[] { return false; },allow)));
    assert(revoked.reads==1 && !revoked.writes && revoked.word==Before);
    for (unsigned cutoff=0;cutoff<6;++cutoff) {
        unsigned checks=0;
        Port timed{Before};
        assert((!changeCommand<Before,After>(timed,allow,[&] { return checks++!=cutoff; })));
        assert(checks==cutoff+1 && timed.writes==unsigned(cutoff>=3));
        assert(timed.reads+timed.status+timed.writes==cutoff);
    }
}
#endif

void dispatchTests() {
#ifdef ORCHARD_COLD_JOB
    using Case=job_fixture::Case;
#ifdef ORCHARD_COLD_OPEN
    using Opening=job_fixture::Opening;
    for (bool direct:{true,false}) for (bool buffered:{true,false}) {
        for (unsigned i=1;i<unsigned(Opening::count);++i)
            checkDispatch(DispatchFault::none,direct,buffered,Case::normal,Opening(i));
        for (Case cut:{Case::loseDecode,Case::loseLead,Case::loseReturn,Case::loseClose})
            checkDispatch(DispatchFault::none,direct,buffered,cut,Opening::success);
    }
    std::printf("GP106 owner: four fresh opens through copy, %u refusals, 16 resets. Host only.\n",
                4*(unsigned(Opening::count)-2));
#endif
    for (bool direct:{true,false}) for (bool buffered:{true,false})
        for (unsigned i=1;i<unsigned(Case::count);++i)
            checkDispatch(DispatchFault::none,direct,buffered,Case(i));
    std::printf("GP106 combined worker: four complete jobs, %u interruptions, one open each. Host only.\n",
                4*(unsigned(Case::count)-2));
#endif
#ifdef ORCHARD_COLD_COPY
    checkCommandWord<0,2>();
    checkCommandWord<2,6>();
    checkCommandWord<6,2>();
    checkCommandWord<2,0>();
    std::puts("GP106 command: 262144 initial words, 524288 status words, 24 cutoffs, four revocations.");
    using F=DispatchFault;
    constexpr F tests[]={F::none,F::beforeReady,F::taken,F::betweenWill,F::incomplete,F::masked,F::enabledMsi,
        F::changedPcie,F::deadline,F::closed,F::differentOwner,F::changedLoop,F::onLoop,F::inGate,
        F::revokedTicket,F::revokedProducer,F::reopened,F::postMarker,F::postLast,F::wrongQueue,F::staleStart,
        F::msiOnLead,F::msiOnDrain,F::msiOnRelease,F::retireOnLead,F::retireOnDrain,F::retireOnRelease,
        F::ignoreDecode,F::ignoreLead,F::ignoreRelease,F::ignoreClose,
        F::expiredOnDecode,F::expiredOnRestore,F::duplicateOnDecode,F::duplicateOnRestore,
        F::statusOnDecode,F::statusOnRestore,
        F::retired,F::earlyWill,F::earlyOther,F::decodeWill,F::leadWill,F::runningWill,F::releaseWill,
        F::closeWill,F::lateAck,F::failedAck,F::duplicate,F::detach,F::wrongSource,F::lost,F::replaced};
    for (bool privateMapper:{false,true}) for (bool buffered:{false,true})
        for (auto fault:tests) checkDispatch(fault,privateMapper,buffered);
    std::printf("GP106 cold copy: four complete jobs, four spent-ticket checks, %zu interruptions. Host only.\n",
                4*(sizeof(tests)/sizeof(tests[0])-1));
#else
    for (bool privateMapper:{false,true}) for (bool buffered:{false,true})
        for (unsigned i=0;i<unsigned(DispatchFault::end);++i)
            checkDispatch(static_cast<DispatchFault>(i),privateMapper,buffered);
    std::printf("GP106 dispatch: %u rejected routes with no channel page or buffer request.\n",
                4*(1+unsigned(DispatchFault::disabledQueue)-unsigned(DispatchFault::wrongEngine)));
    std::printf("GP106 dispatch: %u refused initialization records before channel access.\n",
                4*(1+unsigned(DispatchFault::postLast)-unsigned(DispatchFault::postDomain)));
    std::printf("GP106 dispatch: four mapped jobs and %u interruptions with the host scheduler. No device.\n",
                4*(unsigned(DispatchFault::end)-1));
#endif
}
