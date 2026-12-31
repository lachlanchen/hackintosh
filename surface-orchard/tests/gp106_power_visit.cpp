// SPDX-License-Identifier: MIT
#include "gp106_probe_fixture.hpp"
#include "../gpu/gp106/PowerVisitService.hpp"
#include <cstdio>
#include <thread>

namespace {
using namespace orchard::pascal;
using Visit=frame::PowerVisit;
using Result=Visit::Result;
constexpr unsigned sentinel=42;
struct Fixture {
    Visit visit;
    IOPCIDevice pci;
    IOService owner;
    IOMapper mapper;
    pmu::Status sample{sentinel};
    unsigned at=0,phase=5,late=0;
    bool deferred=false,revoked=false;
    static inline Fixture *active=nullptr;
    Fixture() {
        active=this;
        board_clock::calls=board_clock::back=0;
        board_clock::step=100;
        pci.parent=&mapper;
        owner.provider=&pci;
        pci.command=0;
        pci.bar.pages[0].words[0]=0x136000a1;
        pci.bar.pages[1].words[0x40c/4]=0x100;
        pci.bar.pages[3].words[0x108/4]=63|(89<<9);
        pci.onAccess=[] {
            auto &s=*active;
            if (s.revoked && !s.deferred) ++s.late;
            if (s.pci.statusCalls==s.at) s.interrupt();
        };
        pci.transition=[](unsigned stage) {
            if (active->phase==stage) active->interrupt();
        };
    }
    void interrupt() {
        assert(!revoked);
        revoked=true;
        if (deferred) assert(visit.willChange()==orchard::PowerDrain::waitUs);
        else visit.invalidate();
    }
    Result take() {
        const auto result=visit.take(pci,owner,sample);
        assert(!mapper.refs && !IOMapper::gSystem->refs && !late);
        assert(!pci.client && pci.closes==(pci.opens && !pci.busy ? 1u : 0u));
        for (const auto &p:pci.bar.pages) assert(p.acquired==p.unmapped && p.acquired==p.released);
        if (result!=Result::observed) assert(sample.word==sentinel);
        const unsigned calls=pci.statusCalls;
        pmu::Status repeat{sentinel};
        assert(visit.take(pci,owner,repeat)==Result::refused && repeat.word==sentinel && pci.statusCalls==calls);
        return result;
    }
};

void checkService() {
    for (unsigned i=0;i<23;++i) {
        Fixture f;
        OrchardGP106PowerVisit service;
        IOWorkLoop loop;
        service.provider=&f.pci;
        service.loop=&loop;
        f.pci.transition=nullptr;
        switch (i) {
        case 0: break;
        case 1: loop.own=true; break;
        case 2: loop.on=true; break;
        case 3: service.loop=nullptr; break;
        case 4: service.provider=&f.mapper; break;
        case 5: f.pci.interestResult=0; break;
        case 6: f.pci.interestResult=kIOPMPowerOn; break;
        case 7: f.pci.duringInterest=[](void *,IOService *s,IOPCIDevice *p) {
            assert(s->powerStateWillChangeTo(0,0,p)==kIOPMAckImplied);
        }; break;
        case 8: service.stop(&f.pci); break;
        case 9: f.pci.transition=[](unsigned stage) {
            auto &p=Fixture::active->pci;
            if (stage==1) assert(p.subscriber->powerStateWillChangeTo(0,0,&p)==
                                 int(orchard::PowerDrain::waitUs));
        }; break;
        case 10: f.pci.removeResult=-1; break;
        case 11: f.pci.transition=[](unsigned stage) {
            auto &p=Fixture::active->pci;
            if (stage==4) p.subscriber->powerStateDidChangeTo(0,0,&p);
        }; break;
        case 12: f.pci.transition=[](unsigned stage) {
            auto &p=Fixture::active->pci;
            if (stage==0) p.subscriber->willTerminate(&p,0);
        }; break;
        case 13: f.pci.transition=[](unsigned stage) {
            auto &p=Fixture::active->pci;
            if (stage==1) p.subscriber->powerStateDidChangeTo(0,0,&p);
        }; break;
        case 14: f.pci.transition=[](unsigned stage) {
            auto &p=Fixture::active->pci;
            if (stage==0) p.subscriber->powerStateWillChangeTo(0,0,p.parent);
        }; break;
        }
        const bool registered=service.enroll(f.pci);
        assert(service.refs==unsigned(registered) && f.pci.refs==service.refs);
        assert(!service.ready() && !service.enroll(f.pci));
        if (registered && i!=15) {
            const auto flags=kIOPMPowerOn|(i==16 ? kIOPMInitialDeviceState : 0);
            if (i!=17) service.powerStateWillChangeTo(flags,i==18 ? 0 : kIOPCIDeviceOnState,&f.pci);
            if (i==19) service.powerStateWillChangeTo(flags,kIOPCIDeviceOnState,&f.pci);
            if (i!=20) service.powerStateDidChangeTo(i==21 ? flags|kIOPMInitialDeviceState : flags,
                                                    kIOPCIDeviceOnState,i==22 ? &f.mapper : service.provider);
        }
        assert(service.ready()==(i==0 || (i>=9 && i<=14) || i==16));
        const auto result=service.finish(f.pci,f.sample);
        assert((result==Result::observed)==(i==0 || i==16));
        if (i && i!=16) assert(f.sample.word==sentinel);
        else assert(orchard_power_reason(f.sample.word)==OrchardQuiet);
        if ((i && i<9) || (i>=15 && i!=16)) assert(!f.pci.statusCalls);
        if (i==9) assert(f.pci.acks==1 && !f.pci.command && result==Result::interrupted);
        if (i==10 || i==13) assert(result==Result::cleanupUnconfirmed);
        if (i==12 || i==14) assert(!f.pci.enables);
        assert((f.pci.subscriber!=nullptr)==(i==10));
        assert(service.refs==unsigned(result==Result::cleanupUnconfirmed) && f.pci.refs==service.refs);
        assert(!f.pci.client && !f.mapper.refs);
        assert(service.finish(f.pci,f.sample)==Result::refused);
    }
}

void checkPolling() {
    using Poll=OrchardGP106PowerVisit::Poll;
    for (unsigned i=0;i<6;++i) {
        Fixture f;
        OrchardGP106PowerVisit service;
        IOWorkLoop loop;
        service.provider=&f.pci;
        service.loop=&loop;
        f.pci.transition=nullptr;
        assert(service.enroll(f.pci));
        assert(service.poll()==Poll::waiting);
        if (i==1) board_clock::back=board_clock::calls+1;
        if (i==2) board_clock::step=250000000;
        assert(service.poll()==((i==1 || i==2) ? Poll::refused : Poll::waiting));
        board_clock::step=100;
        service.powerStateWillChangeTo(kIOPMPowerOn,kIOPCIDeviceOnState,&f.pci);
        service.powerStateDidChangeTo(kIOPMPowerOn,kIOPCIDeviceOnState,&f.pci);
        if (i==3) board_clock::back=board_clock::calls+1;
        if (i==4) board_clock::step=250000000;
        if (i==5) {
            board_clock::step=1000;
            assert(service.ready());
            // Still later than the receipt, but earlier than the last successful poll.
            board_clock::step=100;
        }
        assert(service.poll()==(i==0 ? Poll::ready : Poll::refused));
        board_clock::step=1000;
        assert(service.ready()==(i==0));
        assert(service.finish(f.pci,f.sample)==(i==0 ? Result::observed : Result::refused));
        assert(!f.pci.subscriber && !service.refs && !f.pci.refs);
        assert(i==0 || (!f.pci.opens && !f.pci.statusCalls && f.sample.word==sentinel));
    }
    puts("Power polling: delayed pair and five terminal clock faults passed.");
}

void checkWorker() {
    static unsigned mode, sleeps;
    static unsigned beforeDeregister;
    for (mode=0;mode<11;++mode) {
        Fixture f;
        OrchardGP106PowerVisit service;
        IOWorkLoop loop;
        service.provider=&f.pci;
        service.loop=&loop;
        sleeps=0;
        // Regress by one tick across the successful release -> deregister
        // boundary. This reading is still later than the last owner poll.
        board_clock::regressAt=mode==10 ? beforeDeregister : 0;
        f.pci.transition=[](unsigned stage) {
            if (stage!=4) return;
            if (mode==0) beforeDeregister=board_clock::calls;
            if (mode==10) assert(beforeDeregister>2 && board_clock::calls==beforeDeregister);
            if (mode==6) board_clock::step=250000000;
            if (mode==7) board_clock::back=board_clock::calls+1;
        };
        if (mode==3) loop.own=true;
        if (mode==4) f.pci.removeResult=-1;
        if (mode==9) f.pci.interestResult=0;
        board_clock::sleep=[](unsigned) {
            ++sleeps;
            auto &p=Fixture::active->pci;
            if (mode==1) return;
            if (mode==2) { p.active=false; return; }
            if (mode==5) { board_clock::step=250000000; return; }
            if (mode==8) { p.subscriber->powerStateWillChangeTo(0,0,&p); return; }
            if (sleeps!=3) return;
            p.subscriber->powerStateWillChangeTo(kIOPMPowerOn,kIOPCIDeviceOnState,&p);
            p.subscriber->powerStateDidChangeTo(kIOPMPowerOn,kIOPCIDeviceOnState,&p);
        };
        const auto result=service.observe(f.pci,f.sample);
        board_clock::sleep=nullptr;
        board_clock::regressAt=0;
        const bool opened=mode==0 || mode==4 || mode==6 || mode==7 || mode==10;
        const auto expected=mode==0 ? Result::observed : mode==4 ? Result::cleanupUnconfirmed :
                            opened ? Result::interrupted : Result::refused;
        assert(result==expected);
        assert(sleeps==(opened ? 3u : mode==1 ? 250u : (mode==3 || mode==9) ? 0u : 1u));
        assert(f.pci.opens==unsigned(opened) && f.pci.closes==f.pci.opens && !f.pci.command);
        assert((f.sample.word!=sentinel)==(result==Result::observed));
        assert((f.pci.subscriber!=nullptr)==(mode==4));
        assert(f.pci.refs==unsigned(mode==4) && service.refs==f.pci.refs);
        assert(service.observe(f.pci,f.sample)==Result::refused);
    }
    puts("Power worker: eleven single-open, cancellation, wait and cleanup cases passed.");
}

void checkRegistration() {
    for (unsigned i=0;i<8;++i) {
        Fixture f;
        OrchardGP106PowerVisit service;
        IOWorkLoop loop;
        service.provider=&f.pci;
        service.loop=&loop;
        f.pci.transition=nullptr;
        f.pci.duringInterest=[](void *,IOService *owner,IOPCIDevice *pci) {
            auto *s=static_cast<OrchardGP106PowerVisit *>(owner);
            assert(s->refs==1 && pci->refs==1);
            s->powerStateWillChangeTo(kIOPMPowerOn,kIOPCIDeviceOnState,pci);
            s->powerStateDidChangeTo(kIOPMPowerOn,kIOPCIDeviceOnState,pci);
            assert(!s->ready() && !pci->statusCalls);
        };
        if (i==1) f.pci.interestResult=0;
        if (i==2) f.pci.interestResult=kIOPMPowerOn;
        if (i==3) board_clock::step=250000000;
        if (i==4) board_clock::back=2;
        if (i==5) board_clock::back=3;
        const bool registered=service.enroll(f.pci);
        assert(registered==(i!=1));
        if (i==6) service.powerStateDidChangeTo(kIOPMPowerOn,kIOPCIDeviceOnState,&f.pci);
        if (i==7) {
            loop.own=true;
            assert(service.finish(f.pci,f.sample)==Result::cleanupUnconfirmed);
            assert(service.refs==1 && f.pci.refs==1 && !f.pci.statusCalls);
            loop.own=false;
        }
        const bool accepted=i==0 || i==7;
        const auto result=service.finish(f.pci,f.sample);
        assert(result==(accepted ? Result::observed : Result::refused));
        assert(!f.pci.subscriber && !f.pci.refs && !service.refs && !service.ready());
        assert(accepted || (!f.pci.statusCalls && !f.pci.opens && f.sample.word==sentinel));
    }
    puts("Power registration: eight callback races, clock and ownership cases passed.");
}
}

int main() {
    IOMapper system;
    IOMapper::gSystem=&system;
    checkService();
    checkRegistration();
    checkPolling();
    checkWorker();
    Fixture good;
    assert(good.take()==Result::observed && orchard_power_reason(good.sample.word)==OrchardQuiet);
    assert((good.sample.word&0x3ffff)==(63|(89<<9)));
    assert(good.pci.opens==1 && good.pci.enables==1 && good.pci.disables==1 && !good.pci.command);
    assert(good.pci.bar.calls==4);
    const unsigned clocks=board_clock::calls;
    for (unsigned n=1;n<=clocks;++n) {
        Fixture f;
        board_clock::back=n;
        assert(f.take()==Result::refused && !f.pci.command);
    }
    for (unsigned limit:{1u,12u,50u,100u,clocks/2}) {
        Fixture f;
        board_clock::step=250000000/limit+1;
        assert(f.take()==Result::refused && !f.pci.command);
        if (limit==1) assert(!f.pci.statusCalls && !f.pci.opens);
    }
    Fixture masked;
    masked.pci.command=0x400;
    masked.pci.bar.pages[3].words[0x3c0/4]=1;
    assert(masked.take()==Result::observed && orchard_power_reason(masked.sample.word)==OrchardPowerReset);
    assert(masked.pci.command==0x400);
    for (unsigned stage=0;stage<4;++stage) {
        Fixture f;
        f.phase=stage;
        f.pci.transition=[](unsigned at) {
            if (at==Fixture::active->phase) Fixture::active->pci.decodedBase+=0x1000000;
            if (at==3 && Fixture::active->phase==2) Fixture::active->pci.decodedBase-=0x1000000;
        };
        assert(f.take()==Result::refused && !f.pci.command);
        assert(f.pci.enables==unsigned(stage!=0) && f.pci.disables==f.pci.enables);
        assert(f.pci.bar.calls==(stage<2 ? 0u : 4u));
    }
    for (unsigned i=0;i<16;++i) {
        Fixture f;
        IODeviceMemory replacement;
        switch (i) {
        case 0: f.pci.command=4; break;
        case 1: f.pci.command=2; break;
        case 2: f.pci.power=3; break;
        case 3: f.pci.revision=0x030200a2; break;
        case 4: f.mapper.dedicated=false; break;
        case 5: f.pci.parent=&system; break;
        case 6: f.pci.parent=nullptr; break;
        case 7: f.pci.busy=true; break;
        case 8: f.pci.bar.shift=4096; break;
        case 9: f.visit.invalidate(); break;
        case 10: f.pci.foreignDecode=true; break;
        case 11: f.pci.bar.pages[0].words[0]^=1; break;
        case 12: f.pci.bar.pages[1].words[0x40c/4]|=2; break;
        case 13: f.pci.replacement=&replacement; break;
        case 14: f.pci.bar.pages[2].words[0x50/4]=1; break;
        case 15: f.pci.stuck=true; break;
        }
        assert(f.take()==(i==15 ? Result::cleanupUnconfirmed : Result::refused));
        if (i<10) assert(!f.pci.enables);
        if (i==10) assert(!f.pci.disables && f.pci.command==2);
        if (i==11) assert(f.pci.bar.calls==1);
        if (i==13) assert(!replacement.calls && !f.pci.bar.calls);
    }
    for (unsigned i=1;i<=4;++i) {
        Fixture f;
        f.pci.bar.fail=i;
        assert(f.take()==Result::refused && !f.pci.command);
        Fixture g;
        g.pci.bar.failedDrop=i;
        assert(g.take()==Result::cleanupUnconfirmed && !g.pci.command);
    }
    for (bool pending:{false,true}) {
        for (unsigned i=1;i<=good.pci.statusCalls+4;++i) {
            Fixture f;
            f.deferred=pending;
            if (i<=good.pci.statusCalls) f.at=i;
            else f.phase=i-good.pci.statusCalls-1;
            const auto result=f.take();
            assert(f.revoked && result!=Result::observed);
            if (pending) {
                assert(f.pci.acks==1 && !f.pci.command && f.pci.enables==f.pci.disables);
            } else {
                assert(!f.pci.acks);
                if (f.pci.command) assert(result==Result::cleanupUnconfirmed);
            }
        }
    }
    Fixture race;
    unsigned won=0;
    auto submit=[&] {
        pmu::Status status{sentinel};
        if (race.visit.take(race.pci,race.owner,status)==Result::observed)
            __atomic_add_fetch(&won,1,__ATOMIC_RELAXED);
        else assert(status.word==sentinel);
    };
    std::thread a(submit),b(submit);
    a.join(); b.join();
    assert(won==1 && race.pci.opens==1 && !race.pci.command && !race.mapper.refs);
    std::printf("GP106 power visit: one open, four read-only pages, %u removal and %u power interruptions, "
                "%u clock faults. Host only.\n",good.pci.statusCalls+4,good.pci.statusCalls+4,clocks);
}
