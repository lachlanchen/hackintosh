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
#ifdef ORCHARD_PMU_SETTLE
    unsigned observations=0;
#endif
    Window() {
#ifdef ORCHARD_PMU_SETTLE
        board_clock::waited=0;
#endif
        board_clock::calls=board_clock::back=0;
        board_clock::step=1;
        pci.client=&owner;
        pci.statusEpoch=&epoch;
        pci.parent=&mapper;
        owner.provider=&pci;
        pci.bar.pages[0].words[0]=0x136000a1;
        pci.bar.pages[1].words[0x40c/4]=0x100;
        pci.bar.pages[3].words[0x108/4]=63|(89<<9);
#ifdef ORCHARD_PMU_LIMITS
        pci.bar.pages[3].words[0x100/4]=0x10;
#ifndef ORCHARD_PMU_LINES
        pci.bar.pages[3].words[0x008/4]=0x10;
#endif
#endif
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
#ifdef ORCHARD_PMU_SETTLE
        if (expected) {
            observations=orchard_power_samples(status.word,status.trace);
            assert(observations);
        } else assert(status.trace==0);
#endif
        const unsigned maps=pci.bar.calls,checks=pci.checks;
        assert(!window.take(device,lease,status) && pci.bar.calls==maps && pci.checks==checks);
    }
};

#ifdef ORCHARD_PMU_SETTLE
void settleCases() {
    const unsigned code=OrchardScrubCode, data=OrchardScrubData, both=OrchardScrubBoth;
    const auto report=[](unsigned kind) { return 0x60000000u|(kind<<18); };
    const auto trace=[](unsigned first,unsigned mid,unsigned us) {
        return ORCHARD_TRACE_TAG|first|(mid<<4)|(us<<8);
    };
    for (unsigned a:{code,data,both}) {
        assert(!orchard_power_samples(report(a),trace(a,0,0)));
        assert(!orchard_power_samples(report(OrchardPowerReset),trace(a,0,2000)));
        assert(!orchard_power_samples(report(OrchardBusyCore),trace(a,0,999)));
        assert(orchard_power_samples(report(OrchardBusyCore),trace(a,0,1000))==2);
        for (unsigned b:{code,data,both}) for (unsigned c:{code,data,both}) {
            const bool ok=(a==both || a==b) && (b==both || b==c);
            assert(orchard_power_samples(report(c),trace(a,b,10000))==(ok ? 3 : 0));
            assert(!orchard_power_samples(report(c),trace(a,b,9999)));
            assert(!orchard_power_samples(report(c),trace(a,b,250000)));
        }
    }
    // Changes within a pair, unrelated DMA flags and a new reset are
    // failures, even if the last observation would otherwise look quiet.
    for (unsigned fault=0;fault<10;++fault) {
        PmuRead reads[3];
        reads[0].depth=reads[1].depth=2;
        reads[0].words[1]=6;
        reads[1].words[1]=2;
        if (fault==1) reads[1].flip=3;
        if (fault==2) reads[1].words[1]=10;
        if (fault==3) reads[1].words[0]=1;
        if (fault==4) reads[2].words[1]=4;
        if (fault==5) reads[2].fail=10;
        unsigned pass=0;
        auto read=[&](pp::Field f,uint32_t &v) { return reads[pass](f,v); };
        auto pause=[&](unsigned target,unsigned &us) {
            assert(pass<2 && target==(pass ? 10000u : 1000u));
            ++pass;
            us=target;
            if (fault==7) --us;
            if (fault==8) us=250000;
            if (fault==9 && pass==1) us=20000;
            return fault!=6;
        };
        pp::Status status{45,46};
        assert(pp::settle(read,pause,status)==!fault);
        if (!fault) assert(orchard_power_samples(status.word,status.trace)==3 &&
                           orchard_power_reason(status.word)==OrchardQuiet && pass==2);
        else assert(status.word==45 && status.trace==46);
    }
    static Window *active;
    static unsigned mode,sleeps;
    board_clock::sleep=[](unsigned) {
        ++sleeps;
        auto words=active->pci.bar.pages[3].words;
        if (mode!=7) board_clock::waited+=1000000;
        if (mode==1) words[0x10c/4]=0;
        if (mode==2) words[0x10c/4]=sleeps<10 ? 4 : 0;
        if (mode==3) ++active->epoch;
        if (mode==4) board_clock::back=board_clock::calls+1;
        if (mode==5) board_clock::waited+=250000000;
        if (mode==6) words[0x10c/4]=sleeps<10 ? 2 : 6;
    };
    for (mode=0;mode<8;++mode) {
        Window w;
        active=&w;
        sleeps=0;
        w.pci.bar.pages[3].words[0x10c/4]=6;
        w.pci.bar.pages[3].words[0x100/4]=0;
        w.check(mode==0 ? OrchardScrubBoth : mode<=2 ? OrchardQuiet : 0);
        assert(!w.pci.afterLoss && sleeps<=12);
        if (mode<=2) assert(w.observations==(mode==1 ? 2u : 3u));
        if (mode>=3 && mode<=5) assert(sleeps==1);
        if (mode==7) assert(sleeps==12);
    }
    active=nullptr;
    board_clock::sleep=nullptr;
    puts("GP106 settle: bounded rechecks, scrub progress, release and interruption checks passed.");
}
#endif

#ifdef ORCHARD_PMU_LIMITS
void limitCases() {
    using F=pp::Field;
    constexpr F fields[]={F::engine,F::dma,F::idle,F::control,F::interrupt,F::capacity
#ifdef ORCHARD_PMU_LINES
                           ,F::mask,F::external
#endif
    };
    for (uint32_t irq:{0u,16u,32u,48u,UINT32_MAX,0xbad01000u,0xdead0010u}) {
        for (uint32_t size:{0u,63u,89u<<9,63u|(89u<<9),0xffffffffu,0xdead0201u,0x1003ffffu}) {
            const bool validIrq=pp::detail::readable(irq), simple=irq==0 || irq==16;
            const bool good=validIrq && (!simple ||
                (pp::detail::readable(size) && (size&511u) && ((size>>9)&511u)));
            unsigned depth=simple ? 6 : 5;
            const uint32_t words[]={0,0,0,0x10,irq,size,0,0};
            unsigned marker=ORCHARD_TRACE_TAG;
#ifdef ORCHARD_PMU_LINES
            if (!irq) {
                depth=8;
                marker|=OrchardLinesChecked;
            }
#endif
            for (unsigned fault=0;fault<=(good ? 3*depth : 0);++fault) {
                unsigned n=0;
                auto read=[&](F f,uint32_t &v) {
                    assert(n<2*depth);
                    const unsigned i=n<depth ? n : 2*depth-1-n;
                    assert(fields[i]==f);
                    ++n;
                    v=words[i]^(fault==depth+n && n>depth ? 1u : 0u);
                    return n!=fault;
                };
                pp::Status out{42,67};
                assert(pp::diagnose(read,out)==(good && !fault));
                if (!good || fault) {
                    assert(out.word==42 && out.trace==67);
                    assert(n==(!good ? validIrq ? 6 : 5 : fault>2*depth ? fault-depth : fault));
                    continue;
                }
                const unsigned reason=!simple ? OrchardHaltOther : irq ? OrchardHaltPending : OrchardHaltClear;
                assert(n==depth*2 && orchard_power_reason(out.word)==reason);
                assert((out.word&0x3ffff)==(simple ? size&0x3ffff : 0u));
                assert(!orchard_pmu_report(out.word,initBlocks,bothBlocks,true));
                assert(orchard_power_samples(out.word,marker|reason)==1);
                assert(!orchard_power_samples(out.word,0x34000000u|reason));
                assert(orchard_power_samples(out.word,marker|OrchardScrubBoth|(1161u<<8))==2);
            }
        }
    }
    puts("GP106 limits: status-only HALT and IRQ matrix, reverse readback and interrupted checks passed.");
}
#endif

#ifdef ORCHARD_PMU_LINES
void lineCases() {
    using F=pp::Field;
    static_assert(uint32_t(F::mask)==0x018 && uint32_t(F::external)==0x16c);
    const uint32_t values[]={0,1,16,0xf3,0x7fffffff,0x80000000,0x80000001,~0u,0xbad01000,0xdead1234};
    for (auto mask:values) for (auto error:values) {
        const uint32_t words[]={0,0,0,0x10,0,256u|(256u<<9),mask,error};
        unsigned n=0;
        auto read=[&](F,uint32_t &v) {
            assert(n<16);
            v=words[n<8 ? n : 15-n];
            ++n;
            return true;
        };
        auto wait=[](unsigned,unsigned &) { assert(false); return false; };
        pp::Status s{42,67};
        const bool valid=pp::detail::readable(mask) && pp::detail::readable(error);
        assert(pp::settle(read,wait,s)==valid);
        if (!valid) {
            assert(n==(pp::detail::readable(mask) ? 8u : 7u) && s.word==42 && s.trace==67);
            continue;
        }
        assert(n==16 && orchard_power_samples(s.word,s.trace)==1);
        assert(bool(s.trace&OrchardLocalMask)==bool(mask));
        assert(bool(s.trace&OrchardExternalError)==bool(error>>31));
        assert(!orchard_power_samples(s.word,s.trace^OrchardLinesChecked));
        assert(!orchard_power_samples(s.word,0x38000000u|OrchardHaltClear));
        for (unsigned k:{OrchardLocalMask,OrchardExternalError,OrchardLinesChecked})
            assert(!orchard_power_samples(0x60000000u|(OrchardQuiet<<18)|513,ORCHARD_TRACE_TAG|OrchardQuiet|k));
    }
    puts("GP106 lines: 100 IRQ mask and external error pairs, no address or write.");
}
#endif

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
#ifdef ORCHARD_PMU_LIMITS
    limitCases();
#ifdef ORCHARD_PMU_LINES
    lineCases();
#endif
#else
    reason(3,0x10,OrchardHaltFlag);
#endif
    reason(3,0x40,OrchardAliasFlag);
    reason(3,0x50,OrchardOtherControl);
    reason(4,0x10000201,OrchardQuiet);
    for (unsigned kind=0;kind<64;++kind) {
        const unsigned word=0x60000000u|(kind<<18);
#ifdef ORCHARD_PMU_LIMITS
        const bool empty=kind<OrchardQuiet ? kind!=OrchardHaltFlag : kind==OrchardHaltOther;
        assert(orchard_power_reason(word)==(empty ? kind : 0));
        assert(bool(orchard_power_reason(word|513))==(kind>=OrchardQuiet && kind<=OrchardHaltPending));
#else
        assert(orchard_power_reason(word)==(kind<OrchardQuiet ? kind : 0));
        assert(bool(orchard_power_reason(word|513))==(kind==OrchardQuiet));
#endif
        assert(!orchard_power_reason(word|1) && !orchard_power_reason(word|512));
        for (unsigned tag=0;tag<256;++tag)
            if (tag!=0x60) assert(!orchard_power_reason((tag<<24)|(kind<<18)));
    }
    IOMapper system;
    IOMapper::gSystem=&system;
#ifdef ORCHARD_PMU_SETTLE
    settleCases();
#endif
    Window good;
#ifdef ORCHARD_PMU_LINES
    good.check(OrchardHaltClear);
#elif defined(ORCHARD_PMU_LIMITS)
    good.check(OrchardHaltPending);
#else
    good.check(OrchardQuiet);
#endif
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
    a.check(); b.check(); c.check(); d.check(); e.check(); g.check();
#ifdef ORCHARD_PMU_LINES
    f.pci.bar.pages[3].words[0x008/4]=0x10;
    f.check(OrchardHaltPending);
#elif defined(ORCHARD_PMU_LIMITS)
    f.pci.bar.pages[3].words[0x008/4]=0;
    f.check(OrchardHaltClear);
#else
    f.check(OrchardHaltFlag);
#endif
    board_clock::step=250000000;
    h.check();
    printf("Status lease: %u injected losses, %u with %u later calls; %u PCI calls on expired entry.\n",
           good.pci.statusCalls+good.pci.checks,unsafeTurns,late,h.pci.statusCalls);
#ifdef ORCHARD_PMU_FENCED
    assert(!late && !unsafeTurns && !h.pci.statusCalls && !h.pci.checks);
#endif
    IOMapper::gSystem=nullptr;
    printf("GP106 status: %u device losses, %u clock reversals, four read-only pages. Host only.\n",
           good.pci.checks,clocks-1);
}
