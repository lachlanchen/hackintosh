// SPDX-License-Identifier: MIT
// These are fixture PCIe events, not a replacement BoardLease. Exercise
// Session with its own readbacks, interrupts, address checks and teardown.
enum class SessionFault {
    none,alias,route,extent,stale,reset,wrongPower,wrongDevice,mapper,moved,decodeOnly,publish,postflight,
    badRead,poolAlias,readyAlias,resetAlias,wrongVendor,revoked,unexpectedReset,dmaFault,status,bar,resetBar,resetDMA,
    corrupt,complete,detach,count
};

struct Model {
    SessionFault fault;
    Lease &lease;
    uint64_t &ready,&reset;
    Binding id;
    Placement plan;
    const void *alias=nullptr;

    unsigned event(bool drain) {
        auto &b=lease.board;
        if (bus.reads<2) {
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

static void setupSurvey(Fixture &f) {
    auto &bar=f.pci.bar;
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
    __builtin_memcpy(bar.pages[4].words+0x700/4,e.device,sizeof(e.device));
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

static unsigned surveyRead(ReadFault fault,unsigned n=0) {
    Fixture f;
    setupSurvey(f);
    auto &pci=f.pci;
    auto &bar=pci.bar;
    pci.checks=0;
    Pool pool{f.epoch,f.ticket,{0x400000,0x210000},0,{}};
    uint64_t ready=f.ticket,reset=0,previous=UINT64_MAX-Reservation::readings;
    alignas(page) Reservation owner({f.device,f.hold,{5,8,0},bar.base,6,f.index,ready,reset},pool,bar);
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
        pci.changeAt=n/5+1;
        {
            uint64_t *words[]={&ready,&reset,&f.ready,&f.epoch,&f.ticket};
            pci.changeEpoch=words[n%5];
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
        assert(first!=other && bar.calls==6);
    } else {
        assert(!owner.survey(previous));
        if (fault==ReadFault::overflow) assert(!bar.calls && !pci.checks);
        if (fault==ReadFault::revoke) assert(pci.checks==pci.changeAt);
        if (fault==ReadFault::dead || fault==ReadFault::clear) assert(bar.calls==2);
        if (fault==ReadFault::changed) assert(bar.calls==5);
        if (fault==ReadFault::unpowered) assert(bar.calls==1);
        if (fault==ReadFault::ceOff) assert(bar.calls==6);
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
    alignas(page) Readbacks copies{};
    Board b(f,fault==SessionFault::status ? Fault::lateCopy : Fault::none,copies);
    Lease lease(b,fault==SessionFault::bar ? MapFault::unmap : MapFault::none,2);
    const auto &g=f.grant;
    Binding id{f.epoch,bus.first+2*root*page,bus.first+2*ring*page,g.extent.offset,
               g.extent.offset+page+channelId*512,channelId,g.group,g.runQueue,f.tag};
    Model hw{fault,lease,ready,reset,id,{}};
    assert(place(f.memory,f.evidence,g,f.index,hw.plan));
    if (fault==SessionFault::route) pci.bar.pages[5].words[2]=511;
    if (fault==SessionFault::extent) pool.extent.bytes-=Pool::unit;
    alignas(page) Reservation owner({f.device,f.hold,{g.channel,g.group,g.runQueue},pci.bar.base,
                       uint16_t(pci.command|4),f.index,
                       fault==SessionFault::alias ? f.ticket : ready,reset},pool,pci.bar);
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
    assert(verified && pci.bar.calls==6 && !f.mapper.refs && !bus.allocations);
    pci.bar.surveying=false;
    pci.bar.calls=0;
    if (fault!=SessionFault::decodeOnly) pci.command|=4;
    pci.model=&hw;
    pci.event=[](void *h,bool drain) { return static_cast<Model *>(h)->event(drain); };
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
        assert(fault>=SessionFault::poolAlias && fault<=SessionFault::resetDMA);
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
        const auto rc=worker.releaseAfterReset();
        const bool bad=fault==SessionFault::bar || fault==SessionFault::resetBar;
        assert(rc.bar==(bad ? Cleanup::barFault : Cleanup::released));
        assert(rc.dma==(fault==SessionFault::resetDMA ? kIOReturnNoResources : kIOReturnSuccess));
        blocked();
    } else if (fault>=SessionFault::alias && fault<=SessionFault::badRead) {
        assert(r.transfer==Outcome::refused && !pci.bar.calls && !b.opened);
        assert(r.setup!=kIOReturnSuccess || fault==SessionFault::badRead);
    } else {
        assert(fault==SessionFault::none || fault>=SessionFault::corrupt);
        assert(r.transfer==(fault==SessionFault::corrupt ? Outcome::mismatch : Outcome::copied));
        assert(b.transferred && lease.commits==7 && b.release(id));
    }
    for (const auto &m:pci.bar.pages)
        assert(m.acquired==m.unmapped && m.acquired==m.released);
    const auto cleanup=bus.failComplete ? kIOReturnNoResources : bus.failDetach ? kIOReturnBusy : kIOReturnSuccess;
    if (r.transfer!=Outcome::isolated) assert(r.cleanup==cleanup);
    // A rejected preflight does not consume the unrelated Memory object.
    if (fault>=SessionFault::stale && fault<=SessionFault::decodeOnly)
        assert(!bus.bytes && !bus.releases);
    else f.released(cleanup);
}

void sessionTests() {
    const unsigned changes=5*surveyRead(ReadFault::none);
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
