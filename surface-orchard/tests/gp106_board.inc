// SPDX-License-Identifier: MIT
#include "gp106_probe_fixture.hpp"
#include "../gpu/gp106/FrameProbe.hpp"

namespace {
using namespace orchard::pascal::frame;
struct BoardFixture {
    IOPCIDevice pci;
    IOService owner;
    IOMapper mapper;
    uint64_t epoch=7;
    Lease lease{epoch,0,0xe0000000,2};
    Device device{pci,owner,mapper,{reinterpret_cast<uintptr_t>(IOMapper::gSystem)},epoch};
    uint32_t &id=pci.bar.pages[0].words[0];
    uint32_t &marker=pci.bar.pages[1].words[0x40c/4];
    uint32_t &shadow=pci.bar.pages[2].words[0x50/4];
#ifdef ORCHARD_PMU_WINDOW
    PState wanted=PState::sufficient;
#endif

    explicit BoardFixture(const Buffer &image) {
        assert(image.size()==sizeof(BoardScratch));
        board_clock::calls=board_clock::back=0;
        board_clock::step=1;
        pci.client=&owner;
        pci.parent=&mapper;
        owner.provider=&pci;
        pci.bar.rom=image.data();
        id=0x136000a1;
        marker=0x100;
    }
    void check(BoardStatus expected=BoardStatus::None,bool pre=false) {
        static BoardScratch scratch;
#ifdef ORCHARD_PMU_WINDOW
        pci.bar.scratch=scratch.bytes;
#endif
        std::memset(scratch.bytes,0x2a,sizeof(scratch));
        BoardWindow reader;
        BoardEvidence report{BoardStatus::Layout,0x1111,42,true};
        const bool ok=reader.take(device,lease,scratch,report);
        assert(ok==(expected!=BoardStatus::None));
        const auto checks=pci.checks;
        const auto maps=pci.bar.calls;
        assert(!reader.take(device,lease,scratch,report));
        assert(checks==pci.checks && maps==pci.bar.calls && !mapper.refs && !IOMapper::gSystem->refs);
        for (const auto &p:pci.bar.pages)
            assert(p.acquired==p.unmapped && p.acquired==p.released);
        for (uint8_t byte:scratch.bytes) assert(!byte);
        if (!ok) {
            assert(report.version==0x1111 && report.images==42 && report.preos);
            return;
        }
        assert(report.state==expected);
        if (expected==BoardStatus::Layout) {
            assert(report.version==0x86061234 && report.images==3 && report.preos==pre);
#ifdef ORCHARD_BOOT_LIMITS
            assert(report.initBlocks==(pre ? 0x40009u : 0x50009u));
            assert(report.combinedBlocks==(pre ? 0x140009u : 0u));
#ifdef ORCHARD_PMU_WINDOW
            assert(report.power.state==wanted);
            assert(pp::valid(report.power,report.initBlocks,report.combinedBlocks,pre));
#endif
#endif
        } else {
            assert(!report.version && !report.images && !report.preos);
#ifdef ORCHARD_BOOT_LIMITS
            assert(!report.initBlocks && !report.combinedBlocks);
#ifdef ORCHARD_PMU_WINDOW
            assert(report.power.state==PState::unknown && !report.power.imem && !report.power.dmem);
#endif
#endif
        }
        const unsigned needed=expected==BoardStatus::Initialized ? 2 :
#ifdef ORCHARD_PMU_WINDOW
                              expected==BoardStatus::Layout ? 295 :
#endif
                              expected==BoardStatus::Shadowed ? 3 :
                              expected==BoardStatus::NoHeader ? 4 : 291;
        assert(needed==maps);
    }
};

void checkBoard() {
    IOMapper system;
    IOMapper::gSystem=&system;
    Buffer good=fixture(0,512,true,true,1);
    good.resize(sizeof(BoardScratch),0xff);
    BoardFixture full(good);
    full.check(BoardStatus::Layout,true);
    const auto steps=board_clock::calls;
    const auto checks=full.pci.checks;
#ifdef ORCHARD_PMU_WINDOW
    for (unsigned i=292;i<=295;++i) {
        BoardFixture fault(good);
        fault.pci.bar.fail=i;
        fault.check();
        BoardFixture unmap(good);
        unmap.pci.bar.failedDrop=i;
        unmap.check();
    }
    for (unsigned i=1;i<=3;++i) {
        BoardFixture f(good);
        f.pci.bar.changeGuard=i;
        f.check();
    }
    for (unsigned i=0;i<5;++i) {
        BoardFixture bad(good);
        bad.pci.bar.pmu[i]=0xbadf5040;
        bad.check();
        BoardFixture f(good);
        f.pci.bar.pmu[i]=i==4 ? (19u|(9u<<9)) : i==1 ? 2 : 1;
        f.wanted=i==4 ? PState::tooSmall : i ? PState::occupied : PState::reset;
        f.check(BoardStatus::Layout,true);
    }
#endif
    Buffer simple=fixture(0,512,true,false,2);
    simple.resize(sizeof(BoardScratch));
    BoardFixture(simple).check(BoardStatus::Layout);
#ifdef ORCHARD_BOOT_LIMITS
    // Valid image metadata but a virtual entry outside the direct boot range.
    auto misplaced=good;
    dword(misplaced,primary+512+preos+8,4);
    checksum(misplaced,primary+512,primary);
    Layout parsed{};
    assert(inspect({misplaced.data(),misplaced.size()},parsed)==Result::layoutOnly);
    BoardFixture(misplaced).check(BoardStatus::Unrecognized);
#endif
    simple.at(300)^=1;
    BoardFixture(simple).check(BoardStatus::Unrecognized);
    simple[1]=0;
    BoardFixture(simple).check(BoardStatus::NoHeader);
    std::memset(simple.data(),0xff,4);
    BoardFixture(simple).check();
    for (unsigned value:{1u,2u,3u,~0u}) {
        BoardFixture f(good);
        f.shadow=value;
        f.check(value==1 ? BoardStatus::Shadowed : BoardStatus::None);
    }
    BoardFixture posted(good);
    posted.marker|=2;
    posted.check(BoardStatus::Initialized);
    for (unsigned i:{1u,2u,3u,4u,5u,147u,148u,290u,291u}) {
        BoardFixture fault(good);
        fault.pci.bar.fail=i;
        fault.check();
        BoardFixture unmap(good);
        unmap.pci.bar.failedDrop=i;
        unmap.check();
    }
    for (unsigned i=148;i<=291;++i) {
        BoardFixture change(good);
        change.pci.bar.change=i;
        change.check();
    }
    for (unsigned i:{1u,4u,checks/2,checks-2,checks-1,checks}) {
        BoardFixture lost(good);
        lost.pci.loseAt=i;
        lost.check();
        BoardFixture epoch(good);
        epoch.pci.changeAt=i;
        epoch.pci.changeEpoch=&epoch.epoch;
        epoch.check();
    }
    for (unsigned i:{12u,checks/2,checks-2}) {
        for (unsigned j=0;j<3;++j) {
            BoardFixture f(good);
            f.pci.changeAt=i;
            f.pci.changeWord=j==0 ? &f.id : j==1 ? &f.marker : &f.shadow;
            f.check();
        }
    }
    for (unsigned i:{2u,steps/2,steps}) {
        BoardFixture back(good);
        board_clock::back=i;
        back.check();
    }
    BoardFixture slow(good);
    board_clock::step=1000000000;
    slow.check();
    IOMapper::gSystem=nullptr;
    std::printf("GP106 ROM: 144 pages twice, 144 changed pages, %u owner checks. Host only.\n",checks);
}
}
