// SPDX-License-Identifier: MIT
// These are fixture PCIe events, not a replacement BoardLease. Exercise
// Session with its own readbacks, interrupts, address checks and teardown.
enum class SessionFault {
    none,alias,stale,reset,wrongPower,wrongDevice,mapper,route,extent,publish,postflight,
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

void checkSession(SessionFault fault,bool buffered,unsigned channelId) {
    Fixture f(buffered);
    auto &pci=f.pci;
    pci.command=buffered ? 0x406 : 6;
    pci.bar.calls=0;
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
    case SessionFault::route: ++f.evidence.second.ordinal; break;
    case SessionFault::extent: pool.extent.bytes-=Pool::unit; break;
    case SessionFault::publish: bus.failPublish=true; break;
    case SessionFault::badRead: bus.failRead=2; break;
    case SessionFault::corrupt: bus.changeRead=4; break;
    case SessionFault::complete: bus.failComplete=true; break;
    case SessionFault::detach: bus.failDetach=true; break;
    default: break;
    }
    alignas(page) Reservation owner({f.device,f.hold,{g.channel,g.group,g.runQueue},pci.bar.base,
                       uint16_t(pci.command),f.index,
                       fault==SessionFault::alias ? f.ticket : ready,reset},pool);
    pool={}; // Only the immutable per-board copy authorizes a placement.
    if (fault==SessionFault::poolAlias) hw.alias=&owner;
    if (fault==SessionFault::readyAlias) hw.alias=&ready;
    if (fault==SessionFault::resetAlias) hw.alias=&reset;
    Session job(owner,f.dma,copies),second(owner,f.dma,copies);
    using Cleanup=Card::Cleanup;
    assert(job.releaseAfterReset().bar==Cleanup::refused);
    std::atomic<unsigned> waiting{0};
    auto compete=[&](Session &s) {
        ++waiting;
        while (waiting.load()!=2) std::this_thread::yield();
        return s.run(f.memory,f.evidence,f.tag);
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
    assert(job.run(f.memory,f.evidence,f.tag).setup==kIOReturnBusy);
    assert(second.run(f.memory,f.evidence,f.tag).setup==kIOReturnBusy);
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
    if (fault>=SessionFault::alias && fault<=SessionFault::extent)
        assert(!bus.bytes && !bus.releases);
    else f.released(cleanup);
}

void sessionTests() {
    for (bool buffered:{false,true}) {
        for (unsigned ch:{0,7,511,512,2048,4095}) checkSession(SessionFault::none,buffered,ch);
        for (unsigned i=1;i<unsigned(SessionFault::count);++i)
            checkSession(static_cast<SessionFault>(i),buffered,512);
    }
    std::printf("GP106 reservation: 12 transfers and %u faults with competing workers. Simulated IOKit only.\n",
                2*(unsigned(SessionFault::count)-1));
}
