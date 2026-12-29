// SPDX-License-Identifier: GPL-2.0-only
#ifdef ORCHARD_PEER_POLICY
#include "peer_policy_gate.inc"
#endif
#include "PeerPump.inc"

static OrchardPeerPump *installedPump(MarvellW8897Controller *card) {
    auto *p=OrchardPeerPump::install(card);
#ifdef ORCHARD_PEER_LATE
    assert(p);
    allowPeer(p);
#endif
    return p;
}

static unsigned dispatches;
static bool acceptManagement;
bool OrchardPeerOwner::management() {
    Guard guard(busy);
    orchard::wifi::PeerPortReport ports{};
    assert(guard && !pending && canDispatch() && matches(ports) && task.worker);
    assert(!dispatchManagement(card,host,generation));
    ++dispatches;
    return acceptManagement;
}

static void edge() {
    for (unsigned i=0;i<76;++i) {
        Scenario s;
        auto &c=s.c;
        c.work.gate=false;
        auto *p=installedPump(&c);
        assert(p && !p->measured(&c,&s.host,21) && p->arm(&c,&s.host,21));
        fire();
        auto *port=s.client();
        port->open=port->base=port->peer->bsd=true;
        fire();
        s.host.ready=s.host.paired=true;
        c.work.gate=true;
        assert(s.station.setVIRTUAL_IF_CREATE(&s.request)==kIOReturnSuccess);
        c.work.gate=false;
        assert(!p->measured(nullptr,&s.host,21) && !p->measured(&c,nullptr,21) &&
               !p->measured(&c,&s.host,22) && scheduled->due-now==4000000);
        dispatches=0;
        acceptManagement=i!=7;
        if (i==8) {
            // The callback already started. It must choose an immediate
            // next turn rather than lose the event beneath its idle timer.
            struct Event { OrchardPeerPump *p; Scenario *s; } e{p,&s};
            s.host.arg=&e;
            s.host.wake=[](void *arg) {
                auto &e=*static_cast<Event *>(arg);
                assert(!scheduled->pending && e.p->measured(&e.s->c,&e.s->host,21));
            };
            fire();
            assert(!s.host.wake && !dispatches);
        } else if (i>=12) {
            std::atomic<unsigned> wins{0};
            auto notify=[&] { if (p->measured(&c,&s.host,21)) ++wins; };
            std::thread other(notify);
            notify();
            other.join();
            assert(wins==1);
        } else assert(p->measured(&c,&s.host,21));
        assert(scheduled->pending && scheduled->due==now && !p->measured(&c,&s.host,21));
        bool defer=false;
        auto end=[&] {
            assert(p->requestTerminate(&c,67) && p->willTerminate(&c,67) &&
                   p->didTerminate(&c,67,&defer) && defer);
        };
        if (i>=1 && i<=6) c.work.interrupt=i;
        if (i==9) end();
        if (i==10) s.host.paired=false;
        if (i==11) c.radioState=0;
        const auto stamp=now;
        fire();
        c.work.interrupt=0;
        assert(now==stamp && scheduled->pending && scheduled->due>now);
        const unsigned expected=i==0 || (i>=5 && i<=8) || i>=12;
        assert(dispatches==expected && !p->measured(&c,&s.host,21));
        if (i==0 || i==5 || i==8 || i>=12) {
            assert(!c.terminations && scheduled->due-now==250000000);
            end();
        }
        for (unsigned n=0;n<5 && !c.terminations;++n) fire();
        assert(c.terminations==1 && scheduled->pending && !p->notifications);
        if (!defer) end();
        port->inactive=true;
        port->base=port->open=port->parent=false;
        fire();
        assert(!scheduled->pending && dispatches==expected && p->notifications==1);
        assert(c.refs==1 && s.station.refs==1 && p->refs==1 && !blocks);
        p->detach(&c);
        p->release();
    }
    assert(!scheduled && !pumpLocks && !objects && !blocks);
    puts("Measured actions: 12 queue and teardown boundaries, 64 competing wakeups, no repeated delivery.");
}

#include "peer_cache.inc"
#include "peer_turns.inc"
#ifdef ORCHARD_PEER_STANDBY
#include "peer_standby.inc"
#endif

static void pump() {
#ifdef ORCHARD_PEER_LATE
    lateGate();
#endif
#ifdef ORCHARD_PEER_POLICY
    policyGate();
#endif
    capabilityCache();
    competingCreation();
#ifdef ORCHARD_PEER_STANDBY
    standbyTurns();
    standbyClaims();
#endif
    edge();
    for (pumpFault=1;pumpFault<=5;++pumpFault) {
        Scenario s;
        assert(!OrchardPeerPump::install(&s.c) && !scheduled && !pumpLocks);
    }
    pumpFault=0;
    assert(!objects);
    for (unsigned i=0;i<17;++i) {
        Scenario s;
        auto &c=s.c;
        c.work.gate=false;
        auto *p=installedPump(&c);
        assert(p && p->refs==1 && p->provider==&c && !scheduled->pending);
        assert(!p->arm(nullptr,&s.host,21) && !p->arm(&c,nullptr,21) && !p->arm(&c,&s.host,0));
        assert(!p->arm(&c,&s.host,uint64_t(UINT32_MAX)+1));
        bool defer=false;
        auto end=[&] {
            assert(p->requestTerminate(&c,33));
            assert(p->willTerminate(&c,33));
            assert(p->didTerminate(&c,33,&defer));
        };
        if (i==0) {
            end();
            assert(!defer && !p->arm(&c,&s.host,21));
        } else {
            assert(p->arm(&c,&s.host,21));
            assert(!p->arm(&c,&s.host,21) && p->refs==2 && c.refs==2);
            if (i==1) end();
            if (i==2) c.work.thread=true;
            fire();
            c.work.thread=false;
            if (i>2) {
                auto *port=s.client();
                assert(port && c.refs==3 && scheduled->pending && p->refs==2);
                for (unsigned j=0;j<8;++j) fire();
                if (i==3) end();
                else if (i==4) assert(!p->terminate(7));
                else if (i==5) now+=5000000000ULL;
                else {
                    port->open=port->base=port->peer->bsd=true;
                    fire();
                    if (i==6) end();
                    else if (i==7) now+=100000001;
                    else {
                        s.host.ready=s.host.paired=true;
                        c.work.gate=true;
                        assert(s.station.setVIRTUAL_IF_CREATE(&s.request)==kIOReturnSuccess);
                        assert(!c.reportCalls);
                        c.work.gate=false;
                        for (unsigned j=0;j<6;++j) fire();
                        assert(c.reportCalls==1 && (c.reported&(2|256))==(2|256));
#ifdef ORCHARD_PEER_START
                        assert(c.startReport==11);
#endif
                        if (i==8) end();
                        if (i==9) c.inactive=true;
                        if (i==10) s.host.paired=false;
                        if (i==11) s.station.inactive=true;
                        if (i==15 || i==16) {
                            c.radioState=i==15 ? 0 : -1;
                            c.work.gate=true;
                            assert(!s.owner.peerChannel(&s.station));
                            c.work.gate=false;
                        }
                        if (i==13 || i==14) {
                            port->peer->delayed=true;
                            port->peer->inactive=i==14;
                            end();
                        }
                        if (i==12) {
                            port->blocked=true;
                            end();
                            fire();
                            assert(!c.terminations && c.refs==3);
                            port->blocked=false;
                        }
                    }
                }
                for (unsigned j=0;j<5 && !c.terminations;++j) fire();
                if (i>=8) assert(c.cache.loads==((i==9 || i==11) ? 1u : 2u));
                assert(c.terminations==1 && scheduled->pending && !p->notifications);
                for (unsigned j=0;j<14;++j) {
                    fire();
                    assert(c.terminations==1 && scheduled->pending && c.refs==3);
                }
                if (!defer && i!=4) end();
                assert(!p->notifications && p->refs==2);
                port->inactive=true;
                port->base=port->open=port->parent=false;
                if (i==13 || i==14) {
                    auto *peer=port->peer;
                    assert(peer->requested==unsigned(i==13) && peer->attached);
                    fire();
                    assert(scheduled->pending && !p->notifications && c.refs==3);
                    peer->held=true;
                    peer->finishStop();
                    fire();
                    assert(scheduled->pending && !p->notifications);
                    peer->held=false;
                }
                fire();
                assert(!scheduled->pending && !blocks);
            }
            if (!defer) end();
            assert(!p->arm(&c,&s.host,21));
        }
        assert(!scheduled->pending && c.refs==1 && s.station.refs==1 && p->refs==1);
#ifdef ORCHARD_PEER_ADMISSION
        assert(c.work.refs==2 && c.work.source && c.irq.refs==1 && c.network.refs==1);
#else
        assert(c.work.refs==1 && c.irq.refs==1 && c.network.refs==1);
#endif
        assert(p->notifications==1 && p->lastOptions==33);
        p->detach(&c);
        p->release();
#ifdef ORCHARD_PEER_ADMISSION
        assert(c.work.refs==1 && !c.work.source);
#endif
        assert(!pumpLocks && !scheduled);
    }
    for (unsigned i=0;i<64;++i) {
        Scenario s;
        auto *p=installedPump(&s.c);
        std::atomic<unsigned> wins{0};
        auto begin=[&]() { if (p->arm(&s.c,&s.host,21)) ++wins; };
        std::thread contender(begin);
        begin();
        contender.join();
        assert(wins==1 && scheduled->pending);
        assert(p->requestTerminate(&s.c,55) && p->willTerminate(&s.c,55));
        s.c.work.gate=false;
        bool defer=false;
        std::thread drain([&] { fire(); });
        assert(p->didTerminate(&s.c,55,&defer));
        drain.join();
        assert(!scheduled->pending && scheduled->turns==1);
        assert(p->notifications==1 && p->lastOptions==55 && p->refs==1 && s.c.refs==1);
        p->detach(&s.c);
        p->release();
    }
    for (unsigned i=0;i<64;++i) {
        Scenario s;
        auto *p=installedPump(&s.c);
        bool armed=false,defer=false;
        auto arm=[&] { armed=p->arm(&s.c,&s.host,21); };
        auto stop=[&] { assert(p->willTerminate(&s.c,87)); };
        std::thread competitor([&] { if (i%2) arm(); else stop(); });
        if (i%2) stop(); else arm();
        competitor.join();
        assert(p->didTerminate(&s.c,87,&defer));
        assert(armed==defer && armed==scheduled->pending);
        s.c.work.gate=false;
        if (armed) fire();
        assert(!scheduled->pending && !s.c.client && !p->arm(&s.c,&s.host,21));
        assert(p->notifications==1 && p->lastOptions==87 && p->refs==1 && s.c.refs==1);
        p->detach(&s.c);
        p->release();
    }
    assert(!scheduled && !pumpLocks && !objects && !blocks);
    puts("Peer worker: 5 setup failures, 17 stop orders and 128 start and completion races.");
}
