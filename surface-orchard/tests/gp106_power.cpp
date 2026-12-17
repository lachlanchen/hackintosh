// SPDX-License-Identifier: MIT
#include "../gpu/gp106/PowerDrain.hpp"
#include "../gpu/gp106/Aperture.hpp"
#ifdef ORCHARD_BOARD_AUDIT
#include "../gpu/gp106/Qualification.hpp"
#endif
#include <atomic>
#include <cassert>
#include <cstdio>
#include <thread>
#include <initializer_list>
#include <cstring>

using Drain=orchard::PowerDrain;
using Exit=Drain::Exit;
constexpr uint64_t when=30000000000000;

static Exit finish(Drain &d) {
    return d.leave([] { assert(false); return when; },[] { assert(false); return false; });
}

struct Device {
    Drain &window;
    unsigned interrupt,point=0,reads=0,enables=0,restores=0;
    orchard::Config state{true,0x400,0};
    void tick() {
        if (++point==interrupt) assert(window.will(when)==Drain::waitUs);
    }
    orchard::Config sample() { tick(); return state; }
    bool openExclusive() { assert(window.running()); tick(); return true; }
    bool mapBAR0Page() { assert(window.running()); tick(); return true; }
    bool memoryEnable(bool yes) {
        if (yes) {
            assert(window.running() && state.command==0x400);
            state.command|=2;
            ++enables;
        } else {
            assert(state.command==0x402);
            state.command&=~2u;
            ++restores;
        }
        tick();
        return !yes;
    }
    uint32_t readBoot0() {
        assert(window.running() && state.command==0x402);
        ++reads;
        tick();
        return 0x136000a1;
    }
};

static void identity() {
    unsigned checks=0;
    for (unsigned n=0;n<=checks;++n) {
        Drain d;
        Device pci{d,n};
        orchard::Evidence e;
        assert(d.enter());
        const char *state=orchard::identify(pci,e,d,true);
        assert(pci.state.command==0x400 && pci.enables==pci.restores);
        assert(e.changed==e.restored && e.read==bool(pci.reads));
        if (!n) {
            assert(!std::strcmp(state,"GP106-identified") && e.read && e.restored);
            assert(finish(d)==Exit::complete);
            checks=pci.point;
            assert(checks==11);
        } else {
            assert(std::strcmp(state,"GP106-identified") && !d.running());
            assert(d.leave([] { return when+1; },[&] { return pci.state.command==0x400; })
                    ==Exit::acknowledged);
            assert(!d.enter());
        }
    }
}

static void timeline() {
    Drain d;
    for (int i=0;i<4;i++) {
        assert(!d.running() && d.enter() && d.running() && !d.enter());
        assert(finish(d)==Exit::complete && finish(d)==Exit::interrupted);
    }
    assert(!d.will(when) && !d.enter());
    for (uint64_t stamp:{uint64_t(0),uint64_t(1),uint64_t(2),UINT64_MAX-Drain::sendNs+1,UINT64_MAX}) {
        Drain early;
        assert(early.enter() && !early.will(stamp) && !early.running());
        assert(finish(early)==Exit::interrupted && !early.enter());
    }
    for (uint64_t end:{when-1,when,when+Drain::sendNs-1,when+Drain::sendNs,UINT64_MAX})
        for (bool accepted:{false,true}) {
            Drain active;
            assert(active.enter() && active.will(when)==Drain::waitUs);
            assert(!active.running() && !active.enter());
            unsigned acks=0;
            const auto rc=active.leave([&]{return end;},[&] {
                assert(!active.running() && !active.enter());
                ++acks;
                return accepted;
            });
            const bool onTime=end>=when && end-when<Drain::sendNs;
            assert(acks==unsigned(onTime));
            assert(rc==(onTime ? (accepted ? Exit::acknowledged : Exit::ackFailed) : Exit::expired));
            assert(finish(active)==Exit::interrupted && !active.enter() && !active.will(end));
        }
    for (bool duplicate:{false,true}) {
        Drain active;
        assert(active.enter() && active.will(when)==Drain::waitUs);
        assert(active.leave([&] {
            if (duplicate) assert(!active.will(when+1));
            else active.retire();
            return when+1;
        },[] { assert(false); return false; })==Exit::interrupted);
        assert(!active.enter());
    }
}

static void checked() {
    enum Fault { clear, success, initialLate, atCutoff, backwards, detached, denied, duplicate,
                 retired, duringClock, lateAckFailure, count };
    for (int f=clear;f<count;++f) {
        Drain d;
        assert(d.enter());
        if (f!=clear) assert(d.will(when)==Drain::waitUs);
        unsigned clocks=0,checks=0,acks=0;
        const auto end=d.leaveChecked([&]() -> uint64_t {
            if (!clocks++) return when+(f==initialLate ? Drain::sendNs : 5);
            if (f==duringClock) d.retire();
            return when+(f==atCutoff ? Drain::sendNs : f==backwards ? 4 : Drain::sendNs-1);
        },[&] {
            assert(!checks++ && !acks && clocks==1);
            if (f==duplicate) assert(!d.will(when+10));
            if (f==retired || f==detached) d.retire();
            return f!=denied && f!=detached;
        },[&] {
            assert(!acks++ && checks==1 && clocks==2);
            return f!=lateAckFailure;
        });
        const bool sent=f==success || f==lateAckFailure;
        assert(checks==unsigned(f!=clear && f!=initialLate) && acks==unsigned(sent));
        const auto expected=f==clear ? Exit::complete : f==success ? Exit::acknowledged :
            f==initialLate || f==atCutoff || f==backwards ? Exit::expired :
            f==lateAckFailure || f==denied ? Exit::ackFailed : Exit::interrupted;
        assert(end==expected && finish(d)==Exit::interrupted);
        if (f!=clear) assert(!d.enter() && !d.will(when+100));
    }
}

static void race() {
    for (unsigned i=0;i<256;++i) {
        Drain d;
        std::atomic<bool> go{false};
        unsigned waited=0,acks=0;
        const bool active=i&1;
        if (active) assert(d.enter());
        std::thread event([&] {
            while (!go.load()) std::this_thread::yield();
            waited=d.will(when);
        });
        go.store(true);
        const bool owned=active || d.enter();
        const auto rc=owned ? d.leave([] { return when+1; },[&] { ++acks; return true; }) : Exit::interrupted;
        event.join();
        assert(!d.running() && !d.enter());
        if (waited) assert(waited==Drain::waitUs && owned && rc==Exit::acknowledged && acks==1);
        else assert(!acks && rc==(owned ? Exit::complete : Exit::interrupted));
    }
}

#ifdef ORCHARD_BOARD_AUDIT
static void exclusiveChoice() {
    orchard::Qualification unused,requested;
    orchard::Config never{};
    assert(unused.declineUnused() && !unused.beginIdentity() && !unused.beginMemory(never));
    assert(requested.beginIdentity() && !requested.declineUnused());
    assert(!requested.finishIdentity({}, {}, false) && !requested.declineUnused());
    for (unsigned i=0;i<256;++i) {
        orchard::Qualification q;
        std::atomic<bool> go{false};
        bool station=false;
        std::thread radio([&] {
            while (!go.load()) std::this_thread::yield();
            station=q.declineUnused();
        });
        go.store(true);
        const bool identified=q.beginIdentity();
        radio.join();
        assert(station!=identified && !q.beginIdentity() && !q.declineUnused());
        assert(!q.beginMemory(never));
    }
    puts("GTX: unused retirement and identity mutually exclusive in 256 races. Host only.");
}
#endif

int main() {
#ifdef ORCHARD_BOARD_AUDIT
    exclusiveChoice();
#endif
    identity();
    timeline();
    checked();
    race();
    puts("Power: 11 identity interruptions, four stages, invalid clock, expiry, retirement, failed ack, duplicate and 256 notification races. Host only.");
}
