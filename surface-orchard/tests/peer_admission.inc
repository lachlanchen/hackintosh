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
        assert(c.work.attempts==tries && c.refs==1 && s.station.refs==1 && !blocks && !s.host.accepted);
        p->detach(&c);
        p->release();
        assert(!pumpLocks && !scheduled && !c.work.source && c.work.refs==1 && objects==retained);
    }
    puts("Peer publication: 8 delayed turns resumed, 40 interruptions drained, no repeated attachment.");
}
#endif

static void boundedAdmission() {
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
            assert(!scheduled->pending && p->notifications==1 && c.work.attempts==collisions+1);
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
