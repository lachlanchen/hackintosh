// SPDX-License-Identifier: MIT
#include "gp106_probe_fixture.hpp"
#include "../gpu/gp106/FrameProbe.hpp"
#include "gp106_pmu.inc"

namespace {
using namespace orchard::pascal::frame;
struct Window {
    IOPCIDevice pci;
    IOService owner;
    IOMapper mapper;
    uint64_t epoch=7;
    Device device{pci,owner,mapper,{reinterpret_cast<uintptr_t>(IOMapper::gSystem)},epoch};
    Lease lease{epoch,0,0xe0000000,2};
    Window() {
        board_clock::calls=board_clock::back=0;
        board_clock::step=1;
        pci.client=&owner;
        pci.statusEpoch=&epoch;
        pci.parent=&mapper;
        owner.provider=&pci;
        pci.bar.pages[0].words[0]=0x136000a1;
        pci.bar.pages[1].words[0x40c/4]=0x100;
        pci.bar.pages[3].words[0x108/4]=63|(89<<9);
    }
    void check(unsigned expected=0) {
        BoardWindow window;
        pp::Status status{42};
        assert(window.take(device,lease,status)==bool(expected));
        assert(!mapper.refs && !IOMapper::gSystem->refs && !window.audit.fault==bool(expected));
        for (const auto &p:pci.bar.pages)
            assert(p.acquired==p.unmapped && p.acquired==p.released);
        if (expected) assert(pci.bar.calls==4 && orchard_power_reason(status.word)==expected);
        else assert(status.word==42);
        const unsigned maps=pci.bar.calls,checks=pci.checks;
        assert(!window.take(device,lease,status) && pci.bar.calls==maps && pci.checks==checks);
    }
};

void reason(unsigned field,unsigned value,unsigned kind) {
    PmuRead read;
    read.words[field]=value;
    read.depth=field+1;
    pp::Status result{91};
    for (unsigned n=1;n<=2*read.depth;++n) {
        auto bad=read;
        bad.fail=n;
        assert(!pp::diagnose(bad,result) && result.word==91 && bad.used==n);
        if (n<=read.depth) continue;
        bad=read;
        bad.flip=n;
        assert(!pp::diagnose(bad,result) && result.word==91 && bad.used==n);
    }
    assert(pp::diagnose(read,result) && read.used==2*read.depth);
    assert(orchard_power_reason(result.word)==kind);
    assert((result.word&0x3ffff)==(kind==OrchardQuiet ? value&0x3ffff : 0));
    assert(!orchard_pmu_report(result.word,initBlocks,bothBlocks,true));
}
}

int main() {
    checkPmu();
    reason(0,1,OrchardPowerReset);
    reason(1,4,OrchardScrubCode);
    reason(1,2,OrchardScrubData);
    reason(1,6,OrchardScrubBoth);
    reason(2,1,OrchardBusyCore);
    reason(2,0x8000,OrchardBusyExternal);
    reason(2,3,OrchardBusyBoth);
    reason(2,0x10001,OrchardUnknownIdle);
    reason(3,0x10,OrchardHaltFlag);
    reason(3,0x40,OrchardAliasFlag);
    reason(3,0x50,OrchardOtherControl);
    reason(4,0x10000201,OrchardQuiet);
    for (unsigned kind=0;kind<64;++kind) {
        const unsigned word=0x60000000u|(kind<<18);
        assert(orchard_power_reason(word)==(kind<OrchardQuiet ? kind : 0));
        assert(!orchard_power_reason(word|1) && !orchard_power_reason(word|512));
        assert(bool(orchard_power_reason(word|513))==(kind==OrchardQuiet));
        for (unsigned tag=0;tag<256;++tag)
            if (tag!=0x60) assert(!orchard_power_reason((tag<<24)|(kind<<18)));
    }
    IOMapper system;
    IOMapper::gSystem=&system;
    Window good;
    good.check(OrchardQuiet);
    const unsigned clocks=board_clock::calls;
    unsigned late=0,unsafeTurns=0;
    for (unsigned n=1;n<=good.pci.statusCalls;++n) {
        Window w;
        w.pci.revokeAt=n;
        w.check();
        assert(w.epoch==8);
        late+=w.pci.afterLoss;
        unsafeTurns+=w.pci.afterLoss!=0;
    }
    for (unsigned n=1;n<=good.pci.checks;++n) {
        Window w;
        w.pci.changeAt=n;
        w.pci.changeEpoch=&w.epoch;
        w.check();
        assert(w.epoch==8);
        late+=w.pci.afterLoss;
        unsafeTurns+=w.pci.afterLoss!=0;
    }
    for (unsigned n=1;n<=good.pci.checks;++n) {
        Window w;
        w.pci.loseAt=n;
        w.check();
    }
    for (unsigned n=2;n<=clocks;++n) {
        Window w;
        board_clock::back=n;
        w.check();
    }
    for (unsigned n=1;n<=4;++n) {
        Window a,b,c,d,e;
        a.pci.bar.fail=n;
        b.pci.bar.failedDrop=n;
        c.pci.bar.pages[n-1].shift=4096;
        d.pci.bar.pages[n-1].options=kIOMapInhibitCache;
        e.pci.bar.pages[n-1].extent=4095;
        a.check(); b.check(); c.check(); d.check(); e.check();
        for (unsigned j=0;j+1<n;++j) {
            Window alias;
            alias.pci.bar.pages[n-1].alias=reinterpret_cast<uintptr_t>(alias.pci.bar.pages[j].words);
            alias.check();
        }
    }
    Window a,b,c,d,e,f,g,h;
    a.epoch++;
    b.pci.bar.pages[0].words[0]^=1;
    c.pci.bar.pages[1].words[0x40c/4]|=2;
    d.pci.bar.pages[2].words[0x50/4]=1;
    e.pci.bar.pages[3].words[0x4c/4]=UINT32_MAX;
    f.pci.bar.pages[3].words[0x100/4]=0x10;
    g.pci.power=3;
    a.check(); b.check(); c.check(); d.check(); e.check(); f.check(OrchardHaltFlag); g.check();
    board_clock::step=250000000;
    h.check();
    printf("Status lease: %u injected losses, %u with %u later calls; %u PCI calls on expired entry.\n",
           good.pci.statusCalls+good.pci.checks,unsafeTurns,late,h.pci.statusCalls);
#ifdef ORCHARD_PMU_FENCED
    assert(!late && !unsafeTurns && !h.pci.statusCalls && !h.pci.checks);
#endif
    IOMapper::gSystem=nullptr;
    printf("GP106 status: 12 classes, %u device losses, %u clock reversals, four read-only pages. Host only.\n",
           good.pci.checks,clocks-1);
}
