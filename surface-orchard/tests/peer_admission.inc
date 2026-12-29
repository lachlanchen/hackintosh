// SPDX-License-Identifier: GPL-2.0-only
#ifdef ORCHARD_PEER_TRY_PUBLISH
static void boundedPublication() {
    // Stop before attach, registration, each bind turn and the final witness.
    for (unsigned stage=1;stage<=6;++stage) for (unsigned fault=0;fault<6;++fault)
    for (bool inner:{false,true}) {
        if (inner && stage!=4 && stage!=5) continue;
        Scenario s;
        auto &c=s.c;
        const auto retained=objects;
        c.work.gate=false;
        auto *p=installedPump(&c);
        assert(p && p->prime(&c,&s.host));
        for (unsigned n=1;n<=stage;++n) {
            fire();
            if (n==3) s.client()->open=s.client()->base=true;
        }
        assert(c.work.attempts==stage && c.work.calls==stage && !s.owner.stopping());
        auto *child=c.client;
        const auto attached=c.startReport, bound=c.bindReport;
        const auto pins=objects;
        const unsigned misses=fault==0 ? 7 : fault==1 ? 8 : 1;
        if (inner) s.client()->attemptStep=stage-3;
        else c.work.blocked=misses;
        for (unsigned i=0;i<misses;++i) {
            if (inner) {
                c.work.gateContext=&c.work;
                c.work.beforeEntry=[](void *ctx) { static_cast<IO80211WorkQueue *>(ctx)->blocked=1; };
            }
            fire();
            const unsigned entered=inner ? i+1 : 0;
            assert(c.work.attempts==stage+i+1+entered && c.work.calls==stage+entered);
            assert(c.client==child && c.startReport==attached && c.bindReport==bound && objects==pins);
            assert(c.refs==3 && c.work.refs==3 && s.station.refs==3 && c.network.refs==2 && c.irq.refs==2);
            assert(!c.cache.loads && !s.host.accepted && !c.terminations);
            assert(scheduled->pending && scheduled->due-now==(i==7 ? 1u : 1u<<i)*1000000ULL);
        }
        if (!fault) {
            for (unsigned n=stage+1;n<=7;++n) {
                fire();
                if (n==3) s.client()->open=s.client()->base=true;
            }
            const unsigned calls=7+(inner ? misses+1 : 0);
            assert(c.work.attempts==calls+misses && c.work.calls==calls && !s.owner.stopping());
            assert(c.cache.loads==1 && c.bindReport==3 && c.startReport==11 && !s.host.accepted);
        } else if (fault>1) {
            if (fault==2) now+=5000000000ULL;
            if (fault==3) c.work.disabled=true;
            if (fault==4) {
                if (inner) c.work.beforeEntry=[](void *ctx) {
                    static_cast<IO80211WorkQueue *>(ctx)->beforeEntry=[](void *) { now+=5000000000ULL; };
                };
                else c.work.beforeEntry=[](void *) { now+=5000000000ULL; };
            }
            if (fault==5) {
                if (inner) s.client()->replaceQueue=true;
                else c.work.interrupt=4;
            }
            fire();
            c.work.disabled=false;
            c.work.interrupt=0;
        }
        assert(s.owner.stopping()==bool(fault));
        const bool network=!fault || stage>=2;
        const unsigned tries=c.work.attempts;
        bool defer=false;
        assert(p->requestTerminate(&c,33) && p->willTerminate(&c,33) && p->didTerminate(&c,33,&defer) && defer);
        for (unsigned i=0;i<6 && scheduled->pending;++i) {
            fire();
            if (network && c.terminations && scheduled->pending) {
                auto *port=s.client();
                port->inactive=true;
                port->base=port->open=port->parent=false;
            }
        }
        assert(!scheduled->pending && p->notifications==1 && c.terminations==unsigned(network));
#ifdef ORCHARD_PEER_TRY_SESSION
        assert(c.work.attempts>tries);
#else
        assert(c.work.attempts==tries);
#endif
        assert(c.refs==1 && s.station.refs==1 && !blocks && !s.host.accepted);
        p->detach(&c);
        p->release();
        assert(!pumpLocks && !scheduled && !c.work.source && c.work.refs==1 && objects==retained);
    }
    puts("Peer publication: 8 delayed turns resumed, 40 interruptions drained, no repeated attachment.");
}
#endif

#ifdef ORCHARD_PEER_TRY_SESSION
// Hold the real owner guard inside the family capability getter while
// the off-gate worker tries to promote an already parked interface.
static void promotionDrain() {
    for (unsigned tries=1;tries<=8;++tries) {
        Scenario s;
        auto &c=s.c;
        auto &h=s.host;
        const auto retained=objects;
        c.work.gate=false;
        auto *p=installedPump(&c);
        assert(p && p->prime(&c,&h));
        for (unsigned n=1;n<=7;++n) {
            fire();
            if (n==3) s.client()->open=s.client()->base=true;
        }
        auto *port=s.client();
        assert(c.cache.loads==1 && c.bindReport==3 && c.startReport==11 && !h.second.probe);
        h.first.sampled_ns=now;
        h.first.requested_ns=now-1000;
        assert(p->arm(&c,&h,21));
        struct Held { Scenario &s; OrchardPeerPump *pump; unsigned tries; } held{s,p,tries};
        h.held=&held;
        h.inStandby=[](void *raw) {
            auto &t=*static_cast<Held *>(raw);
            auto &c=t.s.c;
            auto *p=t.pump;
            const auto before=c.work.attempts;
            const auto pins=objects;
            c.work.gate=false;
            for (unsigned n=0;n<t.tries;++n) {
                fire();
                assert(scheduled->pending && scheduled->due-now==(n==7 ? 1u : 1u<<n)*1000000ULL);
                assert(t.s.owner.stopping()==(n==7) && !c.terminations && !t.s.host.second.probe);
            }
            bool defer=false;
            assert(p->requestTerminate(&c,41) && p->willTerminate(&c,41) && p->didTerminate(&c,41,&defer) && defer);
            for (const auto delay:{4u,8u,16u,32u,64u,128u,250u,250u}) {
                fire();
                assert(scheduled->pending && scheduled->due-now==delay*1000000ULL);
                assert(!c.terminations && !p->notifications && objects==pins && c.work.attempts==before);
                assert(!t.s.host.second.probe && !t.s.host.accepted);
            }
            c.work.gate=true;
        };
        c.work.gate=true;
        bool available=true;
        assert(!s.owner.advertisedChannel(&s.station,&available) && !available && !h.inStandby);
        c.work.gate=false;
        for (unsigned n=0;n<6 && scheduled->pending;++n) {
            fire();
            if (c.terminations && scheduled->pending) {
                port->inactive=true;
                port->open=port->base=port->parent=false;
            }
        }
        assert(!scheduled->pending && c.terminations==1 && p->notifications==1);
        assert(c.refs==1 && s.station.refs==1 && !blocks && !h.second.probe && !h.accepted);
        p->detach(&c);
        p->release();
        assert(!pumpLocks && !scheduled && !c.work.source && c.work.refs==1 && objects==retained);
    }
    puts("Peer drain: 8 interrupted promotions, 64 busy cleanup turns; all pins restored.");
}

static void boundedSession() {
    enum { idle, promote, notify, refresh, deliver };
    for (unsigned phase=idle;phase<=deliver;++phase) for (unsigned mode=0;mode<5;++mode) {
        Scenario s;
        auto &c=s.c;
        auto &h=s.host;
        const auto retained=objects;
        c.work.gate=false;
        auto *p=installedPump(&c);
        assert(p && p->prime(&c,&h));
        for (unsigned n=1;n<=7;++n) {
            fire();
            if (n==3) s.client()->open=s.client()->base=true;
        }
        now+=88000000000ULL;
        assert(c.cache.loads==1 && c.bindReport==3 && c.startReport==11);
        auto *port=s.client();
        if (phase!=idle) {
            h.first.sampled_ns=now;
            h.first.requested_ns=now-1000;
            assert(p->arm(&c,&h,21));
        }
        if (phase>=refresh) {
            fire();
            assert(h.second.probe==24 && !s.owner.stopping());
            h.ready=h.paired=true;
            fire();
            c.work.gate=c.work.thread=true;
            assert(s.station.setVIRTUAL_IF_CREATE(&s.request)==kIOReturnSuccess);
            c.work.gate=c.work.thread=false;
            assert(port->accepted && h.accepted==1);
        }
        dispatches=0;
        acceptManagement=true;
        if (phase==deliver) assert(p->measured(&c,&h,21));
        const auto pins=objects;
        const auto tries=c.work.attempts,calls=c.work.calls;
        const unsigned misses=mode==0 ? 5 : mode==1 ? 8 : 1;
        if (phase==notify) {
            // Let the join cross once, then miss the first notification.
            c.work.gateContext=&c.work;
            c.work.beforeEntry=[](void *ctx) { static_cast<IO80211WorkQueue *>(ctx)->blocked=1; };
        }
        for (unsigned i=0;i<misses;++i) {
            if (phase!=notify || i) c.work.blocked=1;
            fire();
            const unsigned joined=phase==notify;
            assert(c.work.attempts==tries+i+1+joined && c.work.calls==calls+joined);
            assert(c.client==port && !dispatches && objects==pins && !c.terminations);
            assert(h.accepted==unsigned(phase>=refresh));
            // On the eighth notification slot the original registration
            // expired at 100 ms. The busy gate now belongs to cleanup.
            const bool expired=phase==notify && i==7;
            const auto delay=expired ? 4u : i==7 ? 1u : 1u<<i;
            assert(scheduled->pending && scheduled->due-now==delay*1000000ULL);
        }
        if (mode!=1) {
            if (mode==2) c.work.disabled=true;
            if (mode==3) c.work.interrupt=4;
            if (mode==4) {
                if (phase==promote) now+=100000001;
                else if (phase==idle) ++h.start.epoch[0];
                else if (phase==notify) now+=5000000001ULL;
                else h.paired=false;
            }
            fire();
            c.work.disabled=false;
            c.work.interrupt=0;
        }
        assert(s.owner.stopping()==bool(mode));
        assert(dispatches==unsigned(phase==deliver && !mode));
        if (!mode) {
            assert(c.work.calls==calls+1+(phase==promote || phase==notify));
            if (phase==promote || phase==notify) assert(h.second.probe==24 && !port->accepted);
        }
        bool defer=false;
        assert(p->requestTerminate(&c,33) && p->willTerminate(&c,33) && p->didTerminate(&c,33,&defer) && defer);
        const auto attempts=c.work.attempts, prior=c.work.calls;
        const auto detached=c.terminations;
        assert(detached==unsigned(mode==4 && phase>=notify));
        c.work.blocked=2;
        for (unsigned n=0;n<2;++n) {
            fire();
            assert(c.work.attempts==attempts+n+1 && c.work.calls==prior && !p->notifications);
            assert(c.refs==3 && c.work.refs==3 && scheduled->pending && c.terminations==detached);
        }
        for (unsigned n=0;n<6 && scheduled->pending;++n) {
            fire();
            if (c.terminations && scheduled->pending) {
                port->inactive=true;
                port->base=port->open=port->parent=false;
            }
        }
        assert(!scheduled->pending && c.terminations==1 && p->notifications==1);
        assert(c.refs==1 && s.station.refs==1 && !blocks);
        p->detach(&c);
        p->release();
        assert(!pumpLocks && !scheduled && !c.work.source && c.work.refs==1 && objects==retained);
    }
    puts("Peer session gate: 5 delayed turns resumed and 20 interrupted; no duplicate claim or delivery.");
}
#endif

static void boundedAdmission() {
#ifdef ORCHARD_PEER_TRY_SESSION
    promotionDrain();
    boundedSession();
#endif
#ifdef ORCHARD_PEER_TRY_PUBLISH
    boundedPublication();
#endif
    for (unsigned mode=0;mode<3;++mode) {
        Scenario s;
        auto &c=s.c;
        IOCommandGate::fail=mode==0;
        c.work.noSource=mode==1;
        c.work.disabled=mode==2;
        assert(!OrchardPeerPump::install(&c) && !c.work.source && c.work.refs==1 && c.refs==1);
        assert(!pumpLocks && !scheduled);
        IOCommandGate::fail=false;
    }
    for (unsigned collisions=0;collisions<=8;++collisions) {
        Scenario s;
        auto &c=s.c;
        c.work.gate=false;
        auto *p=installedPump(&c);
        assert(p && p->prime(&c,&s.host));
        c.work.blocked=collisions;
        for (unsigned i=0;i<collisions;++i) {
            fire();
            assert(c.work.attempts==i+1 && !c.work.calls && !c.client && !c.startReport);
            assert(c.refs==2 && c.work.refs==2 && s.station.refs==1 && c.network.refs==1 && c.irq.refs==1);
            assert(scheduled->pending && scheduled->due-now==(i==7 ? 1u : 1u<<i)*1000000ULL);
        }
        fire();
        if (collisions==8) {
            assert(s.owner.stopping() && !scheduled->pending && c.work.attempts==8 && !c.work.calls);
        } else {
            assert(c.work.attempts==collisions+1 && c.work.calls==1 && c.startReport==8 && !c.client);
            bool defer=false;
            assert(p->requestTerminate(&c,33) && p->willTerminate(&c,33) &&
                   p->didTerminate(&c,33,&defer) && defer);
            for (unsigned i=0;i<6 && scheduled->pending;++i) fire();
            assert(!scheduled->pending && p->notifications==1);
#ifdef ORCHARD_PEER_TRY_SESSION
            assert(c.work.attempts>collisions+1);
#else
            assert(c.work.attempts==collisions+1);
#endif
        }
        assert(c.refs==1 && !c.client && !c.cache.loads && !s.host.accepted && !blocks);
        p->detach(&c);
        p->release();
        assert(c.work.refs==1 && !c.work.source && !pumpLocks && !scheduled);
    }
    for (bool ready:{false,true}) for (unsigned mode=0;mode<10;++mode) {
        Scenario s;
        auto &c=s.c;
        c.work.gate=false;
        auto *p=installedPump(&c);
        assert(p && (ready ? p->arm(&c,&s.host,21) : p->prime(&c,&s.host)));
        assert(!p->prime(&c,&s.host));
        if (!ready) assert(p->arm(&c,&s.host,21));
        assert(!p->arm(&c,&s.host,21));
        c.work.blocked=1;
        fire();
        if (mode==0) now+=5000000000ULL;
        if (mode==1) c.work.disabled=true;
        if (mode==2) s.owner.endAdmission();
        if (mode==3) c.work.beforeEntry=[](void *) { now+=5000000000ULL; };
        if (mode==4) {
            bool defer=false;
            assert(p->requestTerminate(&c,33) && p->willTerminate(&c,33) &&
                   p->didTerminate(&c,33,&defer) && defer);
        }
        if (mode>=5 && mode<=8) c.work.interrupt=mode-4;
        if (mode==9) {
            c.work.gateContext=&s.owner;
            c.work.beforeEntry=[](void *p) { static_cast<OrchardPeerOwner *>(p)->endAdmission(); };
        }
        fire();
        const bool tried=mode==3 || mode>=5;
        assert(!scheduled->pending && !c.client && !c.startReport && !blocks && !c.cache.loads);
        assert(c.work.attempts==1+unsigned(tried) && c.work.calls==unsigned(tried));
        assert(c.refs==1 && c.network.refs==1 && c.irq.refs==1 && s.station.refs==1);
        assert(!p->prime(&c,&s.host) && !p->arm(&c,&s.host,21));
        p->detach(&c);
        p->release();
        assert(c.work.refs==1 && !c.work.source && !pumpLocks && !scheduled);
    }
    puts("Peer gate: 0-7 collisions recovered, 8 stopped without sleeping; 3 install and 20 interruption cases.");
}
