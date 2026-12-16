// SPDX-License-Identifier: MIT
// Reuse the queue model, but make the IOKit adapter itself obtain, validate
// and release every page. Expected offsets come from the independent model.
enum class MapFault {
    none,missing,shift,extent,length,task,unaligned,alias,permissions,cache,
    readbackAlias,controlAlias,dmaAlias,ownerAlias,unmap,resetUnmap,
    lateShift,lateVirtual,lateMode,lateLength,lateTask,
    onEpoch,onTicket,onReady,atRelease,
    xbar,l2,priv,hub,fb,copyOff,otherMC,otherPb,queue,mask,stall,nonstall,ltc,
    maskChanged,lateStall,lateNonstall,lateLtc,
    noClaim,wrongBase,decodeOnly,wrongCommand,power,mapper,shortBar,barShift,
    boot,disabled,dead,loseBoot,losePower,losePci,loseTicket,loseReady,loseOwner,
    loseMapper,loseEnable,lateCommand,noSync,expire,clock,engine,preBusy,
    stuck,outstanding,reserved,overlap,lostFlush,slowFlush,backFlush,count
};

struct Lease final : BoardLease {
    Board &board;
    MapFault fault;
    unsigned index;
    mutable Views views{};
    mutable unsigned commits=0,began=0;
    const Card *card=nullptr;
    mutable unsigned revokedAt=0;
    mutable bool flushing=false;
    bool revoked=false,reset=false;
    Lease(Board &b,MapFault fault,unsigned index):board(b),fault(fault),index(index) {}
    bool admits(const volatile void *p,size_t n) const override {
        return apart(p,n,this,sizeof(*this));
    }

    void expect(channel::FifoPage v,bool readOnly) const {
        auto &bar=board.f.pci.bar;
        for (unsigned n=0;n<bar.expected;++n) {
            if (bar.target[n].offset==v.barOffset) {
                assert(bar.pages[n].alias==reinterpret_cast<uintptr_t>(v.words));
                return;
            }
        }
        const unsigned n=bar.expected++;
        assert(n<10);
        auto &m=bar.pages[n];
        m={};
        m.alias=reinterpret_cast<uintptr_t>(v.words);
        m.options=kIOMapInhibitCache|(readOnly?kIOMapReadOnly:0);
        bar.target[n]={unsigned(v.barOffset),kIOMapAnywhere|kIOMapUnique|m.options};
        if (n!=index) return;
        auto containingPage=[](const void *ptr) {
            return reinterpret_cast<uintptr_t>(ptr)&~uintptr_t(page-1);
        };
        switch (fault) {
        case MapFault::missing: bar.fail=n+1; break;
        case MapFault::shift: m.shift=page; break;
        case MapFault::extent: m.extent-=4; break;
        case MapFault::length: ++m.bytes; break;
        case MapFault::task: ++m.task; break;
        case MapFault::unaligned: ++m.alias; break;
        case MapFault::alias: m.alias=bar.pages[0].alias; break;
        case MapFault::permissions: m.options^=kIOMapReadOnly; break;
        case MapFault::cache: m.options^=kIOMapInhibitCache; break;
        case MapFault::readbackAlias: m.alias=reinterpret_cast<uintptr_t>(&board.readback); break;
        case MapFault::controlAlias: m.alias=containingPage(&board.f.ticket); break;
        case MapFault::dmaAlias: m.alias=containingPage(bus.bytes+page); break;
        case MapFault::ownerAlias: m.alias=containingPage(card); break;
        case MapFault::unmap: m.fail=true; break;
        default: break;
        }
    }

    bool progress() const {
        auto *words=board.cache.words;
        if ((!words[0] && !words[4]) || fault==MapFault::preBusy) return true;
        assert(commits<7);
        auto &target=words[commits==6?4:0];
        auto &other=words[commits==6?0:4];
        if (!flushing) {
            assert(!other && target==1);
            const auto bound=board.slot.words[board.id.channel%512*2];
            if (commits==2) assert(bound && !board.transferred);
            else assert(!bound);
            assert(board.transferred==(commits>=3));
            began=delays;
            flushing=true;
        }
        if (index==commits) {
            switch (fault) {
            case MapFault::stuck: return true;
            case MapFault::outstanding: target=2; return true;
            case MapFault::reserved: target=4; return true;
            case MapFault::overlap: other=1; return true;
            case MapFault::lostFlush: return false;
            case MapFault::slowFlush: board_clock::step=1000000000; return true;
            case MapFault::backFlush: board_clock::step=0; return true;
            default: break;
            }
        }
        const unsigned elapsed=delays-began;
        // The two busy bits can clear independently.
        target=elapsed==0 ? 1 : elapsed==1 ? 3 : elapsed==2 ? 2 : 0;
        if (!target) {
            ++commits;
            flushing=false;
        }
        return true;
    }

    bool held(const Binding &id,const Placement &p) const override {
        if (fault==MapFault::noClaim || revoked) return false;
        if (!board.opened) {
            assert(board.reserve(id,p,views));
            auto &bar=board.f.pci.bar;
            expect({bar.pages[0].words,0,page},true);
            auto *regs=bar.pages[0].words;
            regs[0]=fault==MapFault::boot ? 0x136000a2 : 0x136000a1;
            regs[0x200/4]=fault==MapFault::disabled ? 0 : fault==MapFault::dead ? UINT32_MAX : 0x2030112c;
            regs[0x204/4]=0xa;
            switch (fault) {
            case MapFault::xbar: regs[0x200/4]^=4; break;
            case MapFault::l2: regs[0x200/4]^=8; break;
            case MapFault::priv: regs[0x200/4]^=0x20; break;
            case MapFault::hub: regs[0x200/4]^=0x20000000; break;
            case MapFault::fb: regs[0x200/4]^=0x100000; break;
            case MapFault::copyOff: regs[0x200/4]^=0x200000; break;
            case MapFault::otherMC: regs[0x200/4]^=0x1000; break;
            case MapFault::otherPb: regs[0x204/4]^=2; break;
            case MapFault::queue: regs[0x204/4]=7; break;
            case MapFault::mask: regs[0x204/4]=0x18; break;
            case MapFault::stall: regs[0x100/4]=0x200; break;
            case MapFault::nonstall: regs[0x104/4]=1; break;
            case MapFault::ltc: regs[0x1c0/4]=0x80; break;
            default: break;
            }
            if (!board.host())
                for (const auto &v:{views.selector,views.instance,views.list,views.userd}) expect(v,false);
            for (const auto &v:{views.fifo.global,views.fifo.slot}) expect(v,false);
            expect(views.dmaStatus,true);
            expect(views.copyStatus,true);
            expect(views.flushPage,false);
            if (fault==MapFault::preBusy) board.cache.words[4]=2;
            auto &f=board.f;
            if (fault==MapFault::onEpoch) ++f.epoch;
            if (fault==MapFault::onTicket) ++f.ticket;
            if (fault==MapFault::onReady) ++f.ready;
            if (fault>=MapFault::onEpoch && fault<=MapFault::onReady) revokedAt=f.pci.checks;
        }
        if (fault==MapFault::atRelease && board.f.pci.bar.pages[0].released) {
            assert(!revokedAt && commits==7);
            revokedAt=board.f.pci.checks;
            ++board.f.ticket;
        }
        return progress() && id==board.id && p.ticket==board.p.ticket && p.ordinal==board.p.ordinal &&
               p.runlist==board.p.runlist && p.generation==board.p.generation;
    }

    bool synchronize(const Binding &id,const Placement &p,const status::Sample &,Observation &o) override {
        assert(held(id,p));
        if (!board.observe(id,views,o)) return false;
        if (board.observations!=4) return true;
        auto &f=board.f;
        auto &bar=f.pci.bar;
        auto &m=bar.pages[index];
        switch (fault) {
        case MapFault::resetUnmap: m.fail=true; return false;
        case MapFault::maskChanged: bar.pages[0].words[0x204/4]=8; break;
        case MapFault::lateStall: bar.pages[0].words[0x100/4]=1; break;
        case MapFault::lateNonstall: bar.pages[0].words[0x104/4]=0x80000000; break;
        case MapFault::lateLtc: bar.pages[0].words[0x1c0/4]=4; break;
        case MapFault::lateShift: m.shift=4; break;
        case MapFault::lateVirtual: m.alias+=page; break;
        case MapFault::lateMode: m.options^=kIOMapReadOnly; break;
        case MapFault::lateLength: --m.bytes; break;
        case MapFault::lateTask: ++m.task; break;
        case MapFault::loseBoot: ++bar.pages[0].words[0]; break;
        case MapFault::losePower: ++f.pci.power; break;
        case MapFault::losePci: f.pci.active=false; break;
        case MapFault::loseTicket: ++f.ticket; break;
        case MapFault::loseReady: ++f.ready; break;
        case MapFault::loseOwner: revoked=true; break;
        case MapFault::loseMapper: f.pci.parent=nullptr; break;
        case MapFault::loseEnable: bar.pages[0].words[0x200/4]^=0x1000; break;
        case MapFault::lateCommand: f.pci.command=2; break;
        case MapFault::noSync: return false;
        case MapFault::expire: board_clock::step=1000000000; break;
        case MapFault::clock: board_clock::back=board_clock::calls+1; break;
        default: break;
        }
        return true;
    }
    void isolate(const Binding &id) override {
        if (!board.opened) board.id=id;
        board.isolate(id);
    }
    bool resetConfirmed(const Binding &id) const override {
        return board.isolated && id==board.id && reset;
    }
};

void checkCard(MapFault fault,unsigned n,unsigned channelId,bool buffered) {
    Fixture f(buffered);
    f.grant.channel=channelId;
    f.grant.extent.offset=buffered ? 0x100100000 : 0x4ff000;
    assert(f.prepare()==kIOReturnSuccess);
    alignas(page) Readbacks copies{};
    Board board(f,fault==MapFault::engine?Fault::lateDma:Fault::none,copies);
    Lease lease(board,fault,n);
    auto &bar=f.pci.bar;
    bar.calls=0;
    uint32_t base=bar.base;
    uint16_t command=buffered ? 0x406 : 6;
    f.pci.command=command;
    board_clock::step=1000;
    delays=0;
    board_clock::calls=board_clock::back=0;
    switch (fault) {
    case MapFault::wrongBase: base+=0x1000000; break;
    case MapFault::decodeOnly: command=f.pci.command=2; break;
    case MapFault::wrongCommand: f.pci.command^=0x400; break;
    case MapFault::power: ++f.pci.power; break;
    case MapFault::mapper: f.mapper.dedicated=false; break;
    case MapFault::shortBar: --bar.extent; break;
    case MapFault::barShift: bar.shift=1; break;
    default: break;
    }
    Card card(f.device,base,command,lease,f.dma,f.hold,copies);
    lease.card=&card;
    using Cleanup=Card::Cleanup;
    assert(card.releaseAfterReset()==Cleanup::refused);
    const auto result=card.run();
    const auto good=fault==MapFault::none;
    if (result!=(good?Outcome::copied:Outcome::isolated))
        std::fprintf(stderr,"Card: fault %u, page %u, channel %u, result %d, observation %u\n",
                     unsigned(fault),n,channelId,int(result),board.observations);
    assert(result==(good?Outcome::copied:Outcome::isolated));
    assert(card.run()==Outcome::refused && card.releaseAfterReset()==Cleanup::refused && !f.mapper.refs);
    if (good) {
        assert(board.transferred && !board.isolated && board.release(board.id));
        assert(bar.calls==bar.expected && (bar.calls==9 || bar.calls==10));
        assert(lease.commits==7 && delays==23);
        for (auto word:board.cache.words) assert(!word);
    } else {
        assert(board.isolated && f.dma.discard()==kIOReturnBusy && !bus.detaches);
        if (fault>=MapFault::stuck) {
            assert(lease.commits==n && board.transferred==(n>=3));
            if (fault==MapFault::stuck || fault==MapFault::outstanding)
                assert(delays-lease.began==99);
        } else if (fault==MapFault::unmap || fault==MapFault::atRelease) assert(board.transferred);
        else if (fault!=MapFault::engine) assert(!board.transferred);
        if (fault>=MapFault::onEpoch && fault<=MapFault::atRelease) {
            assert(lease.revokedAt && lease.revokedAt==f.pci.checks);
            if (fault!=MapFault::atRelease) assert(!bar.calls);
        }
        if (fault!=MapFault::unmap && fault!=MapFault::atRelease)
            for (unsigned i=0;i<bar.expected;++i)
                assert(!bar.pages[i].released && !bar.pages[i].unmapped);
        if (fault>=MapFault::lateShift && fault<=MapFault::lateTask)
            assert(board.observations==4);
        if (fault>=MapFault::xbar && fault<=MapFault::ltc) assert(bar.calls==1 && !board.observations);
        if (fault>=MapFault::maskChanged && fault<=MapFault::lateLtc) assert(board.observations==4);
        if (fault>=MapFault::missing && fault<=MapFault::ownerAlias) assert(bar.calls==n+1);
        lease.reset=true;
        const bool unmapFailed=fault==MapFault::unmap || fault==MapFault::resetUnmap;
        assert(card.releaseAfterReset()==(unmapFailed?Cleanup::barFault:Cleanup::released));
        assert(card.releaseAfterReset()==Cleanup::refused);
    }
    for (unsigned i=0;i<bar.expected;++i) {
        const auto &m=bar.pages[i];
        assert(m.acquired==m.unmapped && m.acquired==m.released);
    }
    f.released();
}

void cardTests() {
    unsigned transfers=0,faults=0;
    for (bool buffered:{false,true}) {
        for (unsigned channelId:{0,7,8,511,512,2040,2048,4095}) {
            checkCard(MapFault::none,0,channelId,buffered);
            ++transfers;
        }
        for (unsigned i=1;i<unsigned(MapFault::count);++i) {
            const auto fault=static_cast<MapFault>(i);
            for (unsigned n=fault==MapFault::alias ? 1 : 0;
                 n<(fault<=MapFault::lateTask ? 10 : fault>=MapFault::stuck ? 7 : 1);++n) {
                // Channel 512 needs all ten pages. The last channel shares
                // its aperture offset with the instance across selectors.
                checkCard(fault,n,512,buffered);
                ++faults;
            }
        }
    }
    std::printf("GP106 copy card: %u full transfers, %u faults. IOKit doubles, not hardware.\n",
                transfers,faults);
}
