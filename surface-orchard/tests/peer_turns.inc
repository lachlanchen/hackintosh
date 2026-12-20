// SPDX-License-Identifier: GPL-2.0-only
#ifdef ORCHARD_PEER_TURNS
static void notificationTurns() {
    enum { normal, coalesced, during, timeout, shutdown, late, wrongLink, firstRace, end=firstRace+64 };
    for (unsigned i=0;i<end;++i) {
        Scenario s;
        auto &c=s.c;
        auto &h=s.host;
        c.work.gate=false;
        auto *p=OrchardPeerPump::install(&c);
        assert(p && !p->pulse(&c,&h,21,1) && p->arm(&c,&h,21));
        fire();
        auto *port=s.client();
        port->open=port->base=port->peer->bsd=true;
        fire();
        fire();
        fire();
        assert(!c.cache.loads && scheduled->due-now==16000000);
        h.ready=h.paired=true;
        assert(!p->pulse(nullptr,&h,21,1) && !p->pulse(&c,nullptr,21,1) &&
               !p->pulse(&c,&h,20,1) && !p->pulse(&c,&h,21,0) && !p->pulse(&c,&h,21,3));
        bool deferred=false;
        auto stop=[&] {
            assert(p->requestTerminate(&c,54) && p->willTerminate(&c,54) &&
                   p->didTerminate(&c,54,&deferred) && deferred);
            assert(!p->pulse(&c,&h,21,2));
        };
        if (i==coalesced) {
            c.work.gate=true;
            assert(s.station.setVIRTUAL_IF_CREATE(&s.request)==kIOReturnSuccess);
            c.work.gate=false;
            assert(p->pulse(&c,&h,21,2));
        } else if (i==during) {
            struct Context { OrchardPeerPump *p; Scenario *s; } event{p,&s};
            h.arg=&event;
            h.wake=[](void *v) {
                auto &e=*static_cast<Context *>(v);
                assert(e.p->pulse(&e.s->c,&e.s->host,21,1));
            };
            fire();
            assert(!h.wake && !h.accepted);
        } else if (i>=firstRace) {
            std::atomic<unsigned> done{0};
            auto signal=[&] { if (p->pulse(&c,&h,21,1)) ++done; };
            std::thread racing(signal);
            signal();
            racing.join();
            assert(done==1);
        } else assert(p->pulse(&c,&h,21,1));
        assert(!p->pulse(&c,&h,21,1) && scheduled->due==now);
        if (i==timeout) now=h.second.requested_ns+100000000;
        if (i==shutdown) stop();
        if (i==wrongLink) h.paired=false;
        const auto before=now;
        fire();
        assert(now==before && scheduled->pending && !dispatches);
        if (i==timeout || i==shutdown || i==wrongLink) {
            assert(!h.accepted && !port->accepted && !c.cache.loads);
        } else {
            assert(c.cache.loads==1);
            if (i!=coalesced) {
                assert(!port->accepted && !h.accepted && !s.owner.stopping());
                c.work.gate=true;
                assert(s.station.setVIRTUAL_IF_CREATE(&s.request)==kIOReturnSuccess);
                c.work.gate=false;
                assert(scheduled->due>now && p->pulse(&c,&h,21,2) && scheduled->due==now);
                if (i==late) stop();
                fire();
            }
            assert(h.accepted==1 && !p->pulse(&c,&h,21,2) && !dispatches);
            if (i!=late) assert(port->accepted && !s.owner.stopping() && scheduled->due-now==250000000);
        }
        if (!deferred) stop();
        for (unsigned n=0;n<5 && !c.terminations;++n) fire();
        assert(c.terminations==1 && scheduled->pending && !p->notifications);
        port->inactive=true;
        port->base=port->open=port->parent=false;
        fire();
        assert(!scheduled->pending && p->notifications==1 && c.refs==1 && !p->pulse(&c,&h,21,2));
        p->detach(&c);
        p->release();
    }
    puts("Peer notifications: 7 queue, expiry and shutdown orders, 64 races, no management calls.");
}
#endif

// Exercise both sides of a real queue boundary: a pump turn arriving
// during a family CREATE and a family call already ahead of runAction.
static void competingCreation() {
#ifdef ORCHARD_PEER_TURNS
    dispatches=0;
    notificationTurns();
#endif
    enum { interrupt, queued, change, timeout, stop, expired, limit, measured, backoff, last=backoff+7 };
#ifdef ORCHARD_PEER_TURNS
    constexpr unsigned cases=last;
#else
    constexpr unsigned cases=2;
#endif
    for (unsigned order=0;order<cases;++order) {
        Scenario s;
        auto &c=s.c;
        c.work.gate=false;
        auto *p=OrchardPeerPump::install(&c);
        assert(p && p->arm(&c,&s.host,21));
        fire();
        auto *port=s.client();
        port->open=port->base=port->peer->bsd=true;
        fire();
        s.host.ready=s.host.paired=true;
        fire();
        assert(c.cache.loads==1 && s.owner.creationHistory()==1 && scheduled->pending);
        struct Event { Scenario &s; unsigned order; } e{s,order};
        if (!order || order>=expired) {
            if (order==measured) {
                c.work.gate=true;
                assert(s.station.setVIRTUAL_IF_CREATE(&s.request)==kIOReturnSuccess);
                c.work.gate=false;
                dispatches=0;
                acceptManagement=true;
                assert(p->measured(&c,&s.host,21));
            }
            s.host.arg=&e;
            s.host.wake=[](void *arg) {
                auto &event=*static_cast<Event *>(arg);
                const auto i=event.order;
                const auto turns=i==limit ? 8 : i>=backoff ? i-backoff+1 : 1;
                std::thread pump([&] {
                    for (unsigned k=0;k<turns;++k) {
                        fire();
#ifdef ORCHARD_PEER_TURNS
                        assert(scheduled->pending && scheduled->due-now==(k==7 ? 1u : 1u<<k)*1000000ULL);
#endif
                    }
                });
                pump.join();
                if (i==expired) now=event.s.host.second.requested_ns+100000000;
            };
            c.work.gate=true;
            (void)s.station.setVIRTUAL_IF_CREATE(&s.request);
            c.work.gate=false;
            assert(!s.host.wake);
        } else {
            c.work.gateContext=&e;
            c.work.beforeEntry=[](void *arg) {
                auto &event=*static_cast<Event *>(arg);
                auto &scene=event.s;
                if (event.order==change) scene.host.paired=false;
                if (event.order==timeout) now=scene.host.second.requested_ns+100000000;
                if (event.order==stop)
                    assert(scene.owner.service(&scene.c,&scene.host,21,true)==OrchardPeerOwner::Advance::draining);
                (void)scene.station.setVIRTUAL_IF_CREATE(&scene.request);
            };
            fire();
            assert(!c.work.beforeEntry);
        }
#ifdef ORCHARD_PEER_TURNS
        if (order>=change && order<=limit) {
            assert(!s.host.accepted && !port->accepted && !s.request.bsd_name[0] && !(s.owner.creationHistory()&256));
            if (order==stop || order==limit) assert(s.owner.stopping());
        } else {
            assert(s.host.accepted==1 && !s.owner.stopping() && port->accepted && s.request.bsd_name[0] &&
                   s.owner.creationHistory()==(1|2|256));
            fire();
            if (order==measured) {
                assert(dispatches==1 && !p->measured(&c,&s.host,21));
                fire();
                assert(dispatches==1);
            }
            assert(scheduled->pending && !s.owner.stopping() && c.reported==(1|2|256));
        }
#else
        assert(!port->accepted && !s.request.bsd_name[0] && !(s.owner.creationHistory()&256));
        assert(s.owner.stopping()==!order);
#endif
        bool deferred=false;
        assert(p->requestTerminate(&c,83) && p->willTerminate(&c,83) &&
               p->didTerminate(&c,83,&deferred) && deferred);
        for (unsigned n=0;n<5 && !c.terminations;++n) fire();
        assert(c.terminations==1 && scheduled->pending && !p->notifications);
        port->inactive=true;
        port->base=port->open=port->parent=false;
        fire();
        assert(!scheduled->pending && p->notifications==1 && c.refs==1);
        p->detach(&c);
        p->release();
    }
#ifdef ORCHARD_PEER_TURNS
    puts("Peer pump: both CREATE orders, seven backoffs, five refusal paths, one preserved frame.");
#else
    puts("Peer pump baseline: lost both competing CREATEs, one premature stop.");
#endif
}
