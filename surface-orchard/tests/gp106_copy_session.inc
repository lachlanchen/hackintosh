// SPDX-License-Identifier: MIT
// These are fixture PCIe events, not a replacement BoardLease. Exercise
// Session with its own readbacks, interrupts, address checks and teardown.
enum class SessionFault {
    none,alias,grantAlias,earlyLead,route,extent,stale,reset,wrongPower,wrongDevice,mapper,moved,
    noLead,wrongLead,foreignLead,publish,postflight,badRead,poolAlias,readyAlias,resetAlias,leadAlias,
    wrongVendor,revoked,lostLead,unexpectedReset,dmaFault,status,bar,resetBar,resetDMA,
    contestedOn,ignoredOn,powerOn,movedOn,staleOn,changedOn,
    contestedOff,ignoredOff,powerOff,movedOff,staleOff,changedOff,
    corrupt,complete,detach,count
};

struct Model {
    SessionFault fault;
    Lease &lease;
    uint64_t &ready,&reset,&lead;
    Binding id;
    Placement plan;
    const void *alias=nullptr;
    unsigned switches=0;

    bool changeLead(bool on) {
        auto &b=lease.board;
        auto &pci=b.f.pci;
        assert(lead==plan.ticket && bus.allocations==1 && bus.commands==1 &&
               !bus.releases && !bus.detaches && b.f.dma.discard()==kIOReturnBusy);
        assert(++switches==unsigned(on ? 1 : 2));
        if (on) assert(bus.reads==(plan.system.any()?2:1) && !b.opened && !pci.bar.calls);
        else {
            if (fault==SessionFault::badRead) assert(!b.opened && bus.reads==2);
            else assert(b.transferred && lease.commits==7);
            for (const auto &m:pci.bar.pages) assert(m.acquired==m.released);
        }
        const bool prior=(pci.command&4)!=0;
        assert(prior!=on && pci.command==(on ? 2 : 6)+(pci.command&0x400));
        const auto first=on ? SessionFault::contestedOn : SessionFault::contestedOff;
        const auto n=unsigned(fault)-unsigned(first);
        if (n!=1) pci.command^=4;
        if (n==2) pci.power=3;
        if (n==3) pci.parent=nullptr;
        if (n==4) lead=0;
        if (n==5) pci.command^=0x400;
        return n ? prior : !prior;
    }

    unsigned event(bool drain) {
        auto &b=lease.board;
        if (bus.reads<(plan.system.any()?3:2) || fault==SessionFault::badRead || switches==2) {
            if (fault==SessionFault::postflight && bus.reads==1) ready=0;
            assert(!drain);
            return 0;
        }
        if (!drain) {
            assert(lease.held(id,plan));
            if (alias) b.f.pci.bar.pages[1].alias=reinterpret_cast<uintptr_t>(alias);
            return 0;
        }
        Observation observed{};
        assert(b.observe(id,lease.views,observed));
        if (b.observations==4) {
            switch (fault) {
            case SessionFault::wrongVendor: return 0xffff;
            case SessionFault::revoked: ready=0; break;
            case SessionFault::lostLead: lead=0; break;
            case SessionFault::unexpectedReset: reset=plan.ticket; break;
            case SessionFault::dmaFault: b.dma.words[0x8c/4]=0x8000; break;
            case SessionFault::resetBar: b.f.pci.bar.pages[0].fail=true; return 0;
            case SessionFault::resetDMA: bus.failComplete=true; return 0;
            default: break;
            }
        }
        return 0x10de;
    }
};

static uint32_t *surveyTable(Fixture &f) {
    // The first three pages are capacity evidence. TOP is in the
    // second set of mappings, alongside the route identity and PFIFO.
    return f.pci.bar.pages[4].words+0x700/4;
}

static void setupSurvey(Fixture &f) {
    auto &bar=f.pci.bar;
    board_clock::step=1000;
    board_clock::back=board_clock::calls=0;
    bar.surveying=true;
    bar.calls=0;
    bar.expected=0;
    for (auto &m:bar.pages) m={};
    for (unsigned n:{0,3}) {
        bar.pages[n].words[0]=0x136000a1;
        bar.pages[n].words[0x200/4]=f.memory.enabled.mc;
        bar.pages[n].words[0x204/4]=f.memory.enabled.pb;
        bar.pages[n+1].words[0x40c/4]=2;
    }
    bar.pages[2].words[0xce0/4]=0x307;
    const auto &e=f.evidence.second;
    __builtin_memcpy(surveyTable(f),e.device,sizeof(e.device));
    auto fifo=bar.pages[5].words;
    fifo[1]=e.queueInfo;
    fifo[2]=e.channels;
    __builtin_memcpy(fifo+0x390/4,e.runMask,sizeof(e.runMask));
}

enum class ReadFault {
    none,master,overflow,clear,dead,changed,power,otherBar,unpowered,ceOff,newMask,newPb,badSize,
    missing,release,overlap,wrongPage,revoke
};

static IODeviceMemory replacement;

enum class SlotFault {
    none,absent,drop,shortMap,offset,writable,owner,id,top,fifo,firstBinding,firstState,lastBinding,
    lastState,queueCount,capacity,preempt,interrupt,translation,dma,runlist,engine,
    firstDevice,lastDevice,firstMembership,lastMembership,rewind,expired,count
};

struct SlotInjection {
    SlotFault fault;
    unsigned call,last;
    const void *storage;
    static void inject(void *ctx,IODeviceMemory &bar,IOMemoryMap &m) {
        const auto &s=*static_cast<SlotInjection *>(ctx);
        if (s.call!=bar.calls) return;
        auto fifo=bar.pages[5].words;
        switch (s.fault) {
        case SlotFault::none:
            // Outside the advertised capacity: must not be read.
            if (s.last<511) m.words[2*(s.last+1)]=UINT32_MAX;
            break;
        case SlotFault::drop: m.fail=true; break;
        case SlotFault::shortMap: m.extent=4092; break;
        case SlotFault::offset: m.shift=4096; break;
        case SlotFault::writable: m.options^=kIOMapReadOnly; break;
        case SlotFault::owner: m.alias=reinterpret_cast<uintptr_t>(s.storage); break;
        case SlotFault::id: case SlotFault::top: case SlotFault::fifo:
            m.alias=reinterpret_cast<uintptr_t>(bar.pages[3+unsigned(s.fault)-unsigned(SlotFault::id)].words);
            break;
        case SlotFault::firstBinding: m.words[0]=0x80000001; break;
        case SlotFault::firstState: m.words[1]=1; break;
        case SlotFault::lastBinding: m.words[2*s.last]=1; break;
        case SlotFault::lastState: m.words[2*s.last+1]=UINT32_MAX; break;
        case SlotFault::queueCount: fifo[1]^=1; break;
        case SlotFault::capacity: fifo[2]/=2; break;
        case SlotFault::preempt: fifo[0x634/4]=0x100000; break;
        case SlotFault::interrupt: fifo[0x100/4]=1; break;
        case SlotFault::translation: fifo[0x59c/4]=1; break;
        case SlotFault::dma: fifo[0x5a0/4]=1; break;
        case SlotFault::runlist: fifo[0x284/4+2*(s.call%7)]=s.call&1 ? 1 : 0x100000; break;
        case SlotFault::engine: fifo[0x640/4+2*(s.call%9)]=0x80000000; break;
        case SlotFault::firstDevice: bar.pages[4].words[0x700/4]^=1; break;
        case SlotFault::lastDevice: bar.pages[4].words[0x700/4+route::entries-1]^=1; break;
        case SlotFault::firstMembership: fifo[0x390/4]^=1; break;
        case SlotFault::lastMembership: fifo[0x390/4+(fifo[1]&255)-1]^=1; break;
        case SlotFault::rewind: board_clock::back=board_clock::calls+1; break;
        case SlotFault::expired: board_clock::step=100000000; break;
        default: assert(false);
        }
    }
};

static void slotRead(SlotFault fault,unsigned call,unsigned count=4096) {
    Fixture f;
    setupSurvey(f);
    auto &bar=f.pci.bar;
    bar.pages[5].words[2]=count;
    uint64_t ready=f.ticket,reset=0,lead=0;
    Pool pool{f.epoch,f.ticket,{0x400000,0x210000},0,{}};
    alignas(page) Reservation owner({f.device,f.hold,{5,8,0},bar.base,6,f.index,ready,reset,lead},pool,bar);
    SlotInjection change{fault,call,(count-1)%512,&owner};
    if (fault==SlotFault::absent) bar.fail=call;
    bar.slotContext=&change;
    bar.slotEvent=SlotInjection::inject;
    const auto expected=fault==SlotFault::none;
    assert(owner.survey(0)==expected);
    assert(bar.calls==(expected ? 6+2*((count+511)/512) : call));
    assert(!owner.survey(0));
    if (!expected) {
        Readbacks storage{};
        Session job(owner,f.dma,storage);
        assert(job.run(f.tag).setup==kIOReturnNotReady);
    }
    for (const auto &m:bar.pages) assert(m.acquired==m.unmapped && m.acquired==m.released);
    assert(!bus.allocations && !bus.bytes && !bus.writes && !bus.walks && !f.mapper.refs);
    assert(!lead && !reset && ready==f.ticket && f.pci.command==2);
}

static unsigned surveyRead(ReadFault fault,unsigned n=0) {
    Fixture f;
    setupSurvey(f);
    auto &pci=f.pci;
    auto &bar=pci.bar;
    pci.checks=0;
    Pool pool{f.epoch,f.ticket,{0x400000,0x210000},0,{}};
    uint64_t ready=f.ticket,reset=0,lead=0,previous=UINT64_MAX-Reservation::readings;
    alignas(page) Reservation owner({f.device,f.hold,{5,8,0},bar.base,6,f.index,ready,reset,lead},pool,bar);
    pool={};
    switch (fault) {
    case ReadFault::master: pci.command=6; break;
    case ReadFault::overflow: ++previous; break;
    case ReadFault::clear: bar.pages[1].words[0x40c/4]=0; break;
    case ReadFault::dead: bar.pages[1].words[0x40c/4]=UINT32_MAX; break;
    case ReadFault::changed: bar.pages[4].words[0x40c/4]=6; break;
    case ReadFault::power: pci.power=3; break;
    case ReadFault::otherBar: pci.alternate=&replacement; break;
    case ReadFault::unpowered: bar.pages[0].words[0x200/4]^=0x100000; break;
    case ReadFault::ceOff:
        for (auto i:{0,3}) bar.pages[i].words[0x200/4]^=0x200000;
        break;
    case ReadFault::newMask: bar.pages[3].words[0x200/4]^=0x1000; break;
    case ReadFault::newPb: bar.pages[3].words[0x204/4]^=2; break;
    case ReadFault::badSize: bar.pages[2].words[0xce0/4]=0x207; break;
    case ReadFault::missing: bar.fail=n+1; break;
    case ReadFault::release: bar.pages[n].fail=true; break;
    case ReadFault::overlap: bar.pages[n].alias=reinterpret_cast<uintptr_t>(&owner); break;
    case ReadFault::wrongPage: bar.pages[n].shift=4096; break;
    case ReadFault::revoke:
        pci.changeAt=n/6+1;
        {
            uint64_t *words[]={&ready,&reset,&f.ready,&f.epoch,&f.ticket,&lead};
            pci.changeEpoch=words[n%6];
        }
        break;
    default: break;
    }
    if (fault==ReadFault::none) {
        std::atomic<unsigned> claiming{0};
        auto probe=[&] {
            ++claiming;
            while (claiming.load()!=2) std::this_thread::yield();
            return owner.survey(previous);
        };
        bool other=false;
        std::thread rival([&] { other=probe(); });
        const bool first=probe();
        rival.join();
        assert(first!=other && bar.calls==22);
    } else {
        assert(!owner.survey(previous));
        if (fault==ReadFault::overflow) assert(!bar.calls && !pci.checks);
        if (fault==ReadFault::revoke) assert(pci.checks==pci.changeAt);
        if (fault==ReadFault::dead || fault==ReadFault::clear) assert(bar.calls==2);
        if (fault==ReadFault::changed) assert(bar.calls==5);
        if (fault==ReadFault::unpowered) assert(bar.calls==1);
        if (fault==ReadFault::ceOff) assert(bar.calls==6 && !bar.pages[6].acquired);
        if (fault==ReadFault::newMask || fault==ReadFault::newPb) assert(bar.calls==4);
        if (fault==ReadFault::overlap || fault==ReadFault::missing || fault==ReadFault::wrongPage)
            assert(bar.calls==n+1);
        Readbacks storage{};
        Session work(owner,f.dma,storage);
        assert(work.run(f.tag).setup==kIOReturnNotReady);
    }
    const auto before=pci.checks;
    assert(!owner.survey(previous) && pci.checks==before);
    for (const auto &m:bar.pages) assert(m.acquired==m.unmapped && m.acquired==m.released);
    assert(!bus.allocations && !bus.bytes && !bus.writes && !bus.walks && !f.mapper.refs);
    return before;
}

void checkSession(SessionFault fault,bool buffered,unsigned channelId) {
    Fixture f(buffered);
    auto &pci=f.pci;
    pci.command=buffered ? 0x402 : 2;
    setupSurvey(f);
    f.grant.channel=channelId;
    f.grant.extent={buffered ? 0x100100000ull : 0x4f0000ull,0x210000};
    Pool pool{f.epoch,f.ticket,{f.grant.extent.offset-Pool::unit,0x220000},1,
              {{f.grant.extent.offset-Pool::unit,Pool::unit}}};
    alignas(page) uint64_t ready=f.ticket;
    alignas(page) uint64_t reset=0;
    alignas(page) uint64_t lead=fault==SessionFault::earlyLead ? f.ticket : 0;
    alignas(page) Readbacks copies{};
    Board b(f,fault==SessionFault::status ? Fault::lateCopy : Fault::none,copies);
    Lease lease(b,fault==SessionFault::bar ? MapFault::unmap : MapFault::none,2);
    const auto &g=f.grant;
    Binding id{f.epoch,bus.first+2*root*page,bus.first+2*ring*page,g.extent.offset,
               g.extent.offset+page+channelId*512,channelId,g.group,g.runQueue,f.tag};
    Model hw{fault,lease,ready,reset,lead,id,{}};
    assert(place(f.memory,f.evidence,g,f.index,hw.plan));
    if (fault==SessionFault::route) pci.bar.pages[5].words[2]=511;
    if (fault==SessionFault::extent) pool.extent.bytes-=Pool::unit;
    alignas(page) Reservation owner({f.device,f.hold,{g.channel,g.group,g.runQueue},pci.bar.base,
                       uint16_t(pci.command|4),f.index,
                       fault==SessionFault::alias ? f.ticket : ready,reset,
                       fault==SessionFault::grantAlias ? reset : lead},pool,pci.bar);
    pool={};
    Session job(owner,f.dma,copies),second(owner,f.dma,copies);
    assert(job.run(f.tag).setup==kIOReturnNotReady);
    bool verified=owner.survey(53);
    assert(!owner.survey(53));
    for (const auto &m:pci.bar.pages)
        assert(m.acquired==m.unmapped && m.acquired==m.released);
    if (fault>=SessionFault::alias && fault<=SessionFault::extent) {
        assert(!verified && !bus.bytes && !bus.releases && !f.mapper.refs);
        assert(job.run(f.tag).setup==kIOReturnNotReady);
        return;
    }
    assert(verified && pci.bar.calls==22 && !f.mapper.refs && !bus.allocations);
    pci.bar.surveying=false;
    pci.bar.calls=0;
    lead=f.ticket;
    pci.model=&hw;
    pci.event=[](void *h,bool drain) { return static_cast<Model *>(h)->event(drain); };
    pci.leadEvent=[](void *h,bool on) { return static_cast<Model *>(h)->changeLead(on); };
    delays=0;
    board_clock::step=1000;
    board_clock::back=board_clock::calls=0;
    switch (fault) {
    case SessionFault::stale: ++ready; break;
    case SessionFault::reset: reset=f.ticket; break;
    case SessionFault::wrongPower: pci.power=3; break;
    case SessionFault::wrongDevice: ++pci.revision; break;
    case SessionFault::mapper: f.mapper.dedicated=false; break;
    case SessionFault::moved: pci.alternate=&replacement; break;
    case SessionFault::noLead: lead=0; break;
    case SessionFault::wrongLead: ++lead; break;
    case SessionFault::foreignLead: pci.command|=4; break;
    case SessionFault::publish: bus.failPublish=true; break;
    case SessionFault::badRead: bus.failRead=2; break;
    case SessionFault::corrupt: bus.changeRead=4; break;
    case SessionFault::complete: bus.failComplete=true; break;
    case SessionFault::detach: bus.failDetach=true; break;
    default: break;
    }
    if (fault==SessionFault::poolAlias) hw.alias=&owner;
    if (fault==SessionFault::readyAlias) hw.alias=&ready;
    if (fault==SessionFault::resetAlias) hw.alias=&reset;
    if (fault==SessionFault::leadAlias) hw.alias=&lead;
    using Cleanup=Card::Cleanup;
    assert(job.releaseAfterReset().bar==Cleanup::refused);
    std::atomic<unsigned> waiting{0};
    auto compete=[&](Session &s) {
        ++waiting;
        while (waiting.load()!=2) std::this_thread::yield();
        return s.run(f.tag);
    };
    Report other{};
    std::thread rival([&] { other=compete(second); });
    const auto first=compete(job);
    rival.join();
    const bool won=first.setup!=kIOReturnBusy;
    assert(won==(other.setup==kIOReturnBusy));
    const auto r=won ? first : other;
    auto &worker=won ? job : second;
    auto &loser=won ? second : job;
    auto blocked=[&] { assert(worker.releaseAfterReset().bar==Cleanup::refused); };
    assert(r.complete()==(fault==SessionFault::none));
    assert(job.run(f.tag).setup==kIOReturnBusy);
    assert(second.run(f.tag).setup==kIOReturnBusy);
    blocked();
    if (r.transfer==Outcome::isolated) {
        assert(fault>=SessionFault::poolAlias && fault<=SessionFault::changedOff);
        assert(hw.switches==unsigned(fault>=SessionFault::contestedOff ? 2 : 1));
        if (fault>=SessionFault::contestedOn && fault<=SessionFault::changedOn)
            assert(!pci.bar.calls && !b.opened && r.setup==kIOReturnIOError);
        if (fault>=SessionFault::contestedOff) assert(lease.commits==7 && b.transferred);
        if (hw.alias) assert(pci.bar.calls==2 && !b.observations && !b.transferred);
        assert(r.cleanup==kIOReturnBusy && f.dma.discard()==kIOReturnBusy && !bus.detaches);
        assert(loser.releaseAfterReset().bar==Cleanup::refused);
        reset=f.grant.ticket;
        blocked();
        ready=0;
        f.ticket=0;
        blocked();
        f.ready=0;
        blocked();
        ++f.epoch;
        ++reset;
        blocked();
        --reset;
        if (lead) blocked();
        lead=0;
        pci.command&=~4u; // independent reset, not a request from the session
        const auto rc=worker.releaseAfterReset();
        const bool bad=fault==SessionFault::bar || fault==SessionFault::resetBar;
        assert(rc.bar==(bad ? Cleanup::barFault : Cleanup::released));
        assert(rc.dma==(fault==SessionFault::resetDMA ? kIOReturnNoResources : kIOReturnSuccess));
        blocked();
    } else if (fault>=SessionFault::alias && fault<=SessionFault::badRead) {
        assert(hw.switches==unsigned(fault==SessionFault::badRead ? 2 : 0));
        assert(bool(pci.command&4)==(fault==SessionFault::foreignLead));
        assert(r.transfer==Outcome::refused && !pci.bar.calls && !b.opened);
        assert(r.setup!=kIOReturnSuccess || fault==SessionFault::badRead);
    } else {
        assert(fault==SessionFault::none || fault>=SessionFault::corrupt);
        assert(hw.switches==2 && pci.command==(buffered ? 0x402u : 2u));
        assert(r.transfer==(fault==SessionFault::corrupt ? Outcome::mismatch : Outcome::copied));
        assert(b.transferred && lease.commits==7 && b.release(id));
    }
    for (const auto &m:pci.bar.pages)
        assert(m.acquired==m.unmapped && m.acquired==m.released);
    const auto cleanup=bus.failComplete ? kIOReturnNoResources : bus.failDetach ? kIOReturnBusy : kIOReturnSuccess;
    if (r.transfer!=Outcome::isolated) assert(r.cleanup==cleanup);
    // A rejected preflight does not consume the unrelated Memory object.
    if (fault>=SessionFault::stale && fault<=SessionFault::foreignLead)
        assert(!bus.bytes && !bus.releases);
    else f.released(cleanup);
}

void sessionTests() {
    unsigned faults=0;
    for (unsigned count=16;count<=4096;count*=2) {
        const unsigned last=6+2*((count+511)/512);
        slotRead(SlotFault::none,last,count);
        for (unsigned i=7;i<=last;++i)
            for (unsigned n=1;n<unsigned(SlotFault::count);++n) {
                slotRead(SlotFault(n),i,count);
                ++faults;
            }
    }
    std::printf("GP106 channel survey: 9 capacities, %u rejected fixtures; no hardware I/O.\n",faults);
    const unsigned changes=6*surveyRead(ReadFault::none);
    assert(changes>=100);
    for (unsigned i=1;i<=unsigned(ReadFault::badSize);++i) surveyRead(ReadFault(i));
    for (unsigned i=0;i<6;++i)
        for (auto fault:{ReadFault::missing,ReadFault::release,ReadFault::overlap,ReadFault::wrongPage})
            surveyRead(fault,i);
    for (unsigned i=0;i<changes;++i) surveyRead(ReadFault::revoke,i);
    std::printf("GP106 survey: two competing readers, %u faults, %u ownership interruptions; simulated.\n",
                unsigned(ReadFault::badSize)+6*4,changes);
    for (bool buffered:{false,true}) {
        for (unsigned ch:{0,7,511,512,2048,4095}) checkSession(SessionFault::none,buffered,ch);
        for (unsigned i=1;i<unsigned(SessionFault::count);++i)
            checkSession(static_cast<SessionFault>(i),buffered,512);
    }
    std::printf("GP106 reservation: 12 transfers and %u faults with competing workers. Simulated IOKit only.\n",
                2*(unsigned(SessionFault::count)-1));
}
