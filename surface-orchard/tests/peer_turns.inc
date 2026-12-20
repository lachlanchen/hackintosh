// SPDX-License-Identifier: GPL-2.0-only
// Exercise both sides of a real queue boundary: a pump turn arriving
// during a family CREATE and a family call already ahead of runAction.
static void competingCreation() {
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
            assert(!port->accepted && !s.request.bsd_name[0] && !(s.owner.creationHistory()&256));
            if (order==stop || order==limit) assert(s.owner.stopping());
        } else {
            assert(!s.owner.stopping() && port->accepted && s.request.bsd_name[0] &&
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
