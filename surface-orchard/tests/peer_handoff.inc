// SPDX-License-Identifier: GPL-2.0-only
// The two C++ work queues share the actual probe, not a second copy of
// its registration. Only the Apple service and port objects are fixtures.
#include "peer_owner_fixture.hpp"
#include "PeerReceipt.inc"
#include "peer_input.inc"

namespace {
namespace Host=MarvellW8897MlanHost;
using Result=OrchardPeerOwner::Result;
struct Handoff {
    uint64_t token;
#ifdef ORCHARD_PEER_STANDBY
    bool primed=false;
#endif
    MarvellW8897Controller card;
    IO80211SkywalkInterface station;
    Host::Context host;
    OrchardPeerOwner::Update updates[6];
    unsigned committed=0,read=0;

    Handoff(orchard_probe &first,orchard_probe &second)
        :token(first.token),host{first,second,first.reads.owner,t_u32(first.token)} {
        card.fMlanContext=&host;
        card.wifi=&station;
        station.controller=&card;
        host.connectLock=host.mainCall=&host;
    }
    void enter(t_u64 stamp) {
        assert(!Host::active && !Host::locked);
        Host::active=&host;
        Host::clockNs=now=stamp;
        Host::fault=Host::scheduled=0;
    }
    void leave(unsigned scheduled) {
        assert(Host::active==&host && !Host::locked && Host::scheduled==scheduled);
        Host::active=nullptr;
    }
    OrchardPeerPort &port() {
        assert(card.client);
        return *static_cast<OrchardPeerPort *>(card.client);
    }
};
static Handoff *path;
}

#include "peer_management.inc"

#ifdef ORCHARD_PEER_STANDBY
static void parkIdlePort() {
    auto &c=path->card;
    c.work.gate=false;
    using A=OrchardPeerOwner::Advance;
#ifdef ORCHARD_PEER_ADMISSION
    OrchardPeerEntry entry;
    assert(entry.install(&c,&c.work) && entry.arm(now));
    auto prime=[&] { return c.owner.attendedService(&c,&path->host,0,false,entry); };
#else
    auto prime=[&] { return c.owner.standbyService(&c,&path->host,false); };
#endif
#ifdef ORCHARD_PEER_STEADY
    assert(prime()==A::waiting && !c.client);
    assert(prime()==A::waiting && c.client && !path->port().waiting);
#endif
    assert(prime()==A::waiting);
    auto &p=path->port();
    p.open=p.base=p.peer->bsd=true;
    assert(prime()==A::parked && c.cache.loads==1 && c.cache.bits[4]==1 && !c.cache.bits[3]);
#ifdef ORCHARD_PEER_ADMISSION
    entry.remove();
#endif
}

extern "C" void peer_handoff_park(orchard_probe *first,orchard_probe *second,
        const orchard_secondary *startup,void *adapter,t_u64 stamp,int late) {
    assert(!path && !objects && !blocks && first && second && !first->token && !second->token);
    path=new Handoff(*first,*second);
    path->enter(stamp);
    path->primed=true;
    auto &h=path->host;
    h.adapter=adapter;
    h.secondary=startup;
    path->station.stationAddress(startup->original[0],true);
    h.associated=h.published=0;
    auto &c=path->card;
#ifdef ORCHARD_PEER_LATE
    if (late) {
        assert(!first->family_ns && !first->armed && !c.client && !c.cache.loads);
        path->leave(0);
        return;
    }
#endif
    parkIdlePort();
    auto &p=path->port();
    if (late) {
        c.work.gate=true;
        path->leave(0);
        return;
    }
    c.work.gate=c.work.thread=true;
    apple80211_virt_if_create_data req{1,{},0,6,{}};
    memcpy(req.mac,startup->local,6);
    assert(c.owner.typedStandby(&path->station,req)==kIOReturnSuccess);
    assert(!strcmp(req.bsd_name,"awdl8") && !p.accepted && !c.owner.peerChannel(&path->station));
    c.work.thread=false;
    path->leave(0);
}

#ifdef ORCHARD_PEER_DEMAND
#ifdef ORCHARD_PEER_INTENT
extern "C" void peer_handoff_name(t_u64 stamp) {
#else
extern "C" void peer_handoff_demand(t_u64 stamp) {
#endif
    assert(path && path->primed);
    path->enter(stamp);
    auto &c=path->card;
    auto &h=path->host;
    auto &p=h.peerProbe;
    assert(p.held_token && p.held_token==p.token && p.held_ns && !p.requested_ns);
    h.published=h.associated=1;
    h.linkGeneration=t_u32(p.held_token);
#ifdef ORCHARD_PEER_LATE
    assert(!c.client && !c.cache.loads && !p.box.cancelled);
    parkIdlePort();
    c.work.gate=true;
    assert(!path->port().accepted && !p.requested_ns && !Host::scheduled);
#endif
    for (unsigned fault:{6u,7u,8u,9u}) {
        Host::fault=fault;
        assert(!Host::requestPeer(&h,true) && !Host::scheduled && p.family_ns==~t_u64(0));
        h.closing=false;
        h.published=h.associated=1;
        h.linkGeneration=t_u32(p.held_token);
    }
    Host::fault=0;
    assert(!Host::requestPeer(&h,false) && !Host::scheduled);
    c.work.thread=true;
    apple80211_virt_if_create_data request{1,{},0,6,{}};
    memcpy(request.mac,h.secondary->local,6);
    auto ask=[&] { return path->station.setVIRTUAL_IF_CREATE(&request); };
    ++request.mac[5];
    assert(ask()!=kIOReturnSuccess && !Host::scheduled && !request.bsd_name[0]);
    --request.mac[5];
    assert(ask()==kIOReturnSuccess && !strcmp(request.bsd_name,"awdl8"));
#ifdef ORCHARD_PEER_INTENT
    assert(ask()==kIOReturnSuccess && p.family_ns==~t_u64(0) && !Host::scheduled);
    c.work.thread=false;
    path->leave(0);
}

extern "C" void peer_handoff_demand(t_u64 stamp) {
    path->enter(stamp);
    auto &c=path->card;
    auto &h=path->host;
    auto &p=h.peerProbe;
    assert(p.held_token && p.held_token==p.token && !p.requested_ns && !p.box.cancelled);
    c.work.thread=true;
    apple80211_virt_if_create_data request{1,{},0,6,{}};
    memcpy(request.mac,h.secondary->local,6);
    auto ask=[&] { return path->station.setVIRTUAL_IF_CREATE(&request); };
    assert(ask()==kIOReturnSuccess && !strcmp(request.bsd_name,"awdl8") && !Host::scheduled);
    auto *iface=path->port().peer;
    apple80211_awdl_sync_enabled enabled{};
    auto listen=[&] { return iface->setAWDL_SYNC_ENABLED(&enabled); };
    // The 24G720 manager's state change sends a zeroed disable, a
    // state update, then an enable in the original zero-version record.
    apple80211_awdl_bssid cluster{1,{0,0x25,0,0xff,0x94,0x73},{0,0x25,0,0xff,0x94,0x74}};
    apple80211_awdl_election_id election{1,430};
    apple80211_awdl_master_channel master{1,6};
    apple80211_awdl_sync_state state{1,1,{},{},0,0};
    memcpy(state.master,iface->portAddress(1),6);
    assert(iface->setAWDL_BSSID(&cluster)==kIOReturnSuccess);
    assert(iface->setAWDL_ELECTION_ID(&election)==kIOReturnSuccess);
    assert(iface->setAWDL_MASTER_CHANNEL(&master)==kIOReturnSuccess);
    assert(listen()==kIOReturnSuccess && !Host::scheduled);
    assert(iface->setAWDL_SYNC_STATE(&state)==kIOReturnSuccess);
    assert(p.family_ns==~t_u64(0) && !Host::scheduled);
    enabled.enabled=1;
    ++h.linkGeneration;
    assert(listen()==kIOReturnNotReady && p.family_ns==~t_u64(0) && !Host::scheduled);
    --h.linkGeneration;
    h.closing=true;
    assert(listen()==kIOReturnNotReady && p.family_ns==~t_u64(0) && !Host::scheduled);
    h.closing=false;
    assert(listen()==kIOReturnNotReady && Host::scheduled==1);
    assert(listen()==kIOReturnNotReady && Host::scheduled==1);
    assert(iface->getAWDL_SYNC_ENABLED(&enabled)==kIOReturnSuccess && !enabled.enabled);
#endif
    assert(p.family_ns==stamp && !p.requested_ns && !path->port().accepted);
    ++Host::clockNs;
    assert(ask()==kIOReturnSuccess && p.family_ns==stamp && !p.requested_ns);
    c.work.thread=false;
    assert(!Host::requestPeer(&h,true) && p.family_ns==stamp);
    path->leave(1);
}
#endif

extern "C" void peer_handoff_private(const t_u8 *local) {
    assert(path && path->primed && !path->host.associated && !path->host.published);
    assert(path->card.work.gate && (!path->card.client || !path->port().accepted) && !path->host.peerProbe.token);
    path->station.stationAddress(local,false);
}
#endif

extern "C" void peer_handoff_begin(orchard_probe *first,orchard_probe *second,t_u64 stamp) {
#ifdef ORCHARD_PEER_STANDBY
    if (path) {
        auto &h=path->host;
        auto &c=path->card;
        assert(path->primed && &h.peerProbe==first && &h.peerRenew==second &&
            h.adapter==first->reads.owner && first->token && !path->token &&
            (!h.linkGeneration || h.linkGeneration==first->token));
        path->enter(stamp);
        path->token=h.linkGeneration=t_u32(first->token);
        h.associated=h.published=1;
        c.work.gate=false;
        assert(c.owner.service(&c,&h,path->token)==OrchardPeerOwner::Advance::renewing);
#ifdef ORCHARD_PEER_STEADY
        // Prepare, attach, publish, park, then renew. No spare gate turn.
        assert(!path->port().accepted && c.work.calls==5);
#else
        assert(!path->port().accepted && c.work.calls==3);
#endif
        c.work.gate=true;
        path->leave(1);
        return;
    }
#endif
    assert(!path && !objects && !blocks && first && second);
    path=new Handoff(*first,*second);
    path->enter(stamp);
    auto &c=path->card;
    using A=OrchardPeerOwner::Advance;
    auto turn=[&] { return c.owner.service(&c,&path->host,path->token); };
    c.work.gate=false;
    assert(turn()==A::waiting && turn()==A::waiting);
    assert(c.work.refs==2 && c.network.refs==2 && c.irq.refs==2);
    auto &p=path->port();
    p.open=p.base=p.peer->bsd=true;
    assert(turn()==A::renewing && c.work.calls==3);
    c.work.gate=true;
    path->leave(1);
}

extern "C" void peer_handoff_create(t_u64 stamp) {
    path->enter(stamp);
    apple80211_virt_if_create_data req{1,{},0,APPLE80211_VIF_AWDL,{}};
    memcpy(req.mac,path->host.peerRenew.result.local[1],sizeof(req.mac));
    auto &owner=path->card.owner;
    const unsigned home=path->host.peerRenew.result.channel;
#ifdef ORCHARD_PEER_TURNS
    auto pulse=[] { return Host::takePeerSignal(&path->host,path->token); };
    assert(pulse()==1 && !pulse() && !Host::scheduled);
#endif
    assert(owner.peerChannel(&path->station)==home);
    using R=OrchardPeerOwner::Refresh;
    auto refresh=[&] { return owner.refreshCapabilities(&path->card,&path->host,path->token); };
    assert(!owner.advertisedChannel(&path->station) && refresh()==R::refused);
    path->card.work.gate=false;
    unsigned loads=1;
    auto expected=R::waiting;
#ifdef ORCHARD_PEER_STANDBY
    if (path->primed) {
        expected=R::claimed;
        loads+=unsigned(home!=6);
    }
#endif
    assert(refresh()==expected && path->card.cache.loads==loads);
    path->card.work.gate=true;
    assert(owner.advertisedChannel(&path->station)==home);
    OrchardPeerOwner::Creation op(path->host.peerRenew.result,req);
    assert(owner.create(&path->station,&req)!=kIOReturnSuccess && !op.name());
    assert(path->station.setVIRTUAL_IF_CREATE(&req)==kIOReturnSuccess);
#ifdef ORCHARD_PEER_TURNS
    assert(Host::scheduled==1 && pulse()==2 && !pulse());
#endif
    assert(!strcmp(reinterpret_cast<const char *>(req.bsd_name),"awdl8"));
    assert(owner.submit(&path->station,op)==kIOReturnNotReady && !op.name());
    path->card.work.gate=false;
    assert(refresh()==R::claimed && path->card.cache.loads==loads);
    path->card.work.gate=true;
    assert(owner.peerChannel(&path->station)==home);
    assert(owner.create(&path->station,&req)!=kIOReturnSuccess);
#ifdef ORCHARD_PEER_TURNS
    assert(!pulse());
    path->leave(1);
#else
    path->leave(0);
#endif
}

#ifdef ORCHARD_PEER_FOLLOW
extern "C" void peer_handoff_oscillator(const t_u64 *stamp) {
    assert(!Host::workerNow && stamp && path && path->host.peerRenew.prediction.measure);
    Host::workerNow=stamp;
    auto &h=path->host;
    Host::following=&h;
    Host::windowJobs=Host::followCalls=0;
    h.windowCall=&h.windowState;
    auto &s=h.peerRenew.prediction;
    assert(!s.wake);
    s.wake=Host::peerWindowSchedule;
    s.wake_context=&h;
}
extern "C" t_u64 peer_follow_due(unsigned state,unsigned calls) {
    auto &h=path->host;
    assert(Host::following==&h && h.windowState==state && Host::followCalls==calls);
    if (state!=2 && state!=10) return 0;
    assert(Host::windowJobs && h.windowNext>*Host::workerNow);
    return h.windowNext;
}
extern "C" void peer_follow_turn() {
    auto &h=path->host;
    const unsigned calls=Host::followCalls;
    assert(h.windowNext==*Host::workerNow);
    if (h.windowState==10) {
        for (unsigned i=0;i<8;++i) {
            auto stale=h;
            stale.windowCall=&stale.windowState;
            stale.mainCall=&stale;
            path->enter(h.windowNext);
            // Use a different main call so a stray wake fails immediately.
            if (i==0) --Host::clockNs;
            if (i==1) Host::clockNs=stale.windowLatest+1;
            if (i==2) ++stale.linkGeneration;
            if (i==3) stale.closing=true;
            if (i==4) stale.associated=0;
            if (i==5) stale.published=0;
            if (i==6) stale.windowCall=stale.mainCall;
            if (i==7) stale.windowToken=2;
            Host::peerWindowFired(&stale,nullptr);
            assert(stale.windowState==11);
            path->leave(0);
        }
    }
    Host::peerWindowFired(&h,nullptr);
    assert(Host::followCalls==calls+1);
    if (h.windowState==11) {
        Host::peerWindowFired(&h,nullptr);
        assert(Host::followCalls==calls+1);
    }
}
extern "C" void peer_follow_enable(t_u64 stamp,int valid) {
    path->enter(stamp);
    auto &port=*path->port().peer;
    auto &p=path->host.peerRenew;
    struct { unsigned a; apple80211_awdl_sync_enabled v; unsigned b; } held{};
    memset(&held,0xab,sizeof(held));
    auto wanted=held;
    if (valid) wanted.v={1,0,1};
    assert((port.getAWDL_SYNC_ENABLED(&held.v)==kIOReturnSuccess)==bool(valid));
    assert(!memcmp(&held,&wanted,sizeof(held)));
    apple80211_awdl_sync_enabled enable{0,0,1};
    const auto generation=p.change.ticket;
    assert((port.setAWDL_SYNC_ENABLED(&enable)==kIOReturnSuccess)==bool(valid));
    assert(!enable.version && !enable.unk1 && enable.enabled==1 && p.change.ticket==generation);
    assert(p.change.phase==OrchardChangeIdle && p.prediction.follow.state==OrchardFollowTaken);
    assert((p.publication.state==OrchardReplyReady)==bool(valid));
    path->leave(0);
}
#endif
extern "C" void peer_handoff_home(t_u64 stamp,bool start,bool finished) {
    path->enter(stamp);
    auto &host=path->host;
    auto token=path->token;
    bool pending=true;
    assert(!Host::homeTurn(&host,token+1,start,pending) && !pending);
    const auto receipt=Host::homeTurn(&host,token,start,pending);
    assert(receipt && (receipt&255)==(host.peerRenew.prediction.home&255) && pending!=finished);
#ifdef ORCHARD_HOME_RECEIPTS
    const auto flags=host.peerRenew.prediction.home;
    assert(!Host::homeReceipts(&host,token+1));
#ifdef ORCHARD_RX_QUALITY
    assert(Host::homeReceipts(&host,token)==((flags&OrchardHomeOpened) ? (0x40000000u|flags) : 0u));
#else
    assert(Host::homeReceipts(&host,token)==((flags&OrchardHomeOpened) ? (0x31000000u|flags) : 0u));
#endif
#endif
#ifdef ORCHARD_RX_EVIDENCE
    assert((receipt>>24)==0x11);
#else
    assert((receipt>>24)==0x10);
#endif
    assert(!Host::homeTurn(&host,token,true,pending) && !pending);
    path->leave(finished ? 0 : 1);
}

extern "C" void peer_handoff_observe(t_u64 stamp,const orchard_peer_binding *link,int bracketed,
                                      const t_u64 *workerNow,int watch) {
    path->enter(stamp);
    auto &owner=path->card.owner;
    auto &renew=path->host.peerRenew;
    orchard_observation request{stationID,peerID,renew.token,*link,100000,100};
    path->card.work.gate=false;
    assert(!owner.observe(request,bracketed));
    path->card.work.gate=true;
    for (unsigned i=0;i<15;++i) {
        auto bad=request;
        switch (i) {
        case 0: ++bad.station; break;
        case 1: ++bad.peer; break;
        case 2: --bad.probe; break;
        case 3: ++bad.binding.association; break;
        case 4: ++bad.binding.epoch[0]; break;
        case 5: ++bad.binding.epoch[1]; break;
        case 6: bad.binding.local[1]^=2; break;
        case 7: bad.binding.remote[0]|=1; break;
        case 8: memcpy(bad.binding.remote,renew.result.bssid,6); break;
        case 9: ++bad.binding.channel; break;
        case 10: bad.ppm=0; break;
        case 11: bad.ppm=1001; break;
        case 12: bad.worst_ns=0; break;
        case 13: bad.worst_ns=16384000; break;
        case 14: Host::clockNs=renew.result.requested_ns+100000000; break;
        }
        assert(!owner.observe(bad,bracketed) && renew.prediction.target.phase==OrchardPredictOff);
        Host::clockNs=stamp;
    }
    // The synchronized software clock was already running at registration.
    // A 16-bit rollover happens before the independently observed edge.
    orchard_local_schedule clock{*link,stationID,peerID,renew.token,79,65535,
        (stamp/1000+1000+65536+8192)*1000-5*Host::localPeriodNs,
        renew.result.requested_ns+100000000,{},static_cast<unsigned char>(watch)};
    // Direct-root test: the scheduler and both election frames agree.
    memcpy(clock.master,link->remote,6);
    if (workerNow) {
        assert(!Host::workerNow && bracketed && *workerNow==stamp);
        assert(!owner.observe(request,false,&clock));
        for (unsigned n=0;n<17;++n) {
            auto bad=clock;
            switch (n) {
            case 0: ++bad.station; break;
            case 1: ++bad.peer; break;
            case 2: ++bad.probe; break;
            case 3: ++bad.binding.epoch[1]; break;
            case 4: ++bad.binding.channel; break;
            case 5: ++bad.binding.association; break;
            case 6: bad.generation=0; break;
            case 7: bad.edge_ns=stamp+1; break;
            case 8: bad.edge_ns=stamp-Host::localPeriodNs; break;
            case 9: bad.expires_ns=stamp; break;
            case 10: ++bad.expires_ns; break;
            case 11: bad.ordinal=UINT64_MAX-1; break;
            case 12: bad.master[0]|=1; break;
            case 13: memset(bad.master,0,6); break;
            case 14: memcpy(bad.master,link->local,6); break;
            case 15: memcpy(bad.master,renew.result.bssid,6); break;
            case 16: bad.watch_group=2; break;
            }
            assert(!owner.observe(request,true,&bad) && renew.prediction.target.phase==OrchardPredictOff);
        }
    }
    assert(owner.observe(request,bracketed,workerNow ? &clock : nullptr) && !owner.observe(request,!bracketed));
    if (workerNow) {
        assert(renew.prediction.local.read_local==Host::readLocalSchedule);
        assert(renew.prediction.local.context==&path->host);
        assert(renew.watch.state==(watch ? OrchardWatchRequested : OrchardWatchOff));
        Host::workerNow=workerNow;
        memset(&clock,0,sizeof(clock));
    }
    assert(renew.prediction.bracketed==bracketed);
    memset(&request,0,sizeof(request));
    path->leave(1);
}

extern "C" void peer_handoff_end(t_u64 stamp,t_u64 opening) {
    path->enter(stamp);
    auto &owner=path->card.owner;
    auto &host=path->host;
    auto &lease=host.peerRenew.watch.lease;
    auto next=host.windowClock;
    next.edge_ns=opening;
    next.ordinal=lease.ordinal;
    next.probe+=11;
    next.expires_ns=lease.requested_ns+100000000;
    assert(stamp==lease.sampled_ns && stamp<host.windowClock.expires_ns);
    path->card.work.gate=false;
    assert(!owner.windowEnd(next));
    path->card.work.gate=true;
    for (unsigned i=0;i<16;++i) {
        auto bad=next;
        switch (i) {
        case 0: ++bad.station; break;
        case 1: ++bad.peer; break;
        case 2: --bad.probe; break;
        case 3: ++bad.binding.association; break;
        case 4: ++bad.binding.epoch[0]; break;
        case 5: ++bad.binding.epoch[1]; break;
        case 6: ++bad.binding.channel; break;
        case 7: ++bad.generation; break;
        case 8: ++bad.edge_ns; break;
        case 9: bad.expires_ns=stamp; break;
        case 10: ++bad.expires_ns; break;
        case 11: bad.expires_ns=opening+4*Host::localPeriodNs+1000000; break;
        case 12: ++bad.ordinal; break;
        case 13: bad.ordinal&=0xffff; break;
        case 14: ++bad.master[5]; break;
        case 15: bad.watch_group=0; break;
        }
        assert(!owner.windowEnd(bad) && lease.phase==OrchardEndOffered);
    }
    assert(owner.windowEnd(next) && lease.phase==OrchardEndReady && !owner.windowEnd(next));
    memset(&next,0,sizeof(next));
    assert(lease.clock.probe==host.peerRenew.token+11 && lease.clock.ordinal==lease.ordinal);
    // The opening call completed in peer_early_trace on its own Context.
    // Exercise the second schedule on this worker, with the same probe.
    host.windowCall=&host.windowState;
    host.windowState=4;
    assert(!host.peerRenew.prediction.wake);
    host.peerRenew.prediction.wake_context=&host;
    host.peerRenew.prediction.wake=[](void *value,t_ptr token,t_u64 measured,t_u64 start,t_u64 latest) {
        auto &h=path->host;
        assert(!Host::active && !Host::windowJobs && value==&h && h.windowState==4);
        path->enter(measured);
        for (unsigned i=0;i<3;++i) {
            Host::peerWindowSchedule(value,token+(i==0),measured,start+(i==1),latest+(i==2));
            assert(h.windowState==4 && !Host::windowJobs);
        }
        Host::peerWindowSchedule(value,token,measured,start,latest);
        Host::peerWindowSchedule(value,token,measured,start,latest);
        assert(h.windowState==6 && Host::windowJobs==1);
        path->leave(0);
    };
    path->leave(1);
}

extern "C" unsigned peer_end_turns(t_u64 *turns,t_u64 drift) {
    auto &h=path->host;
    assert(!Host::active && h.windowState==6 && Host::windowJobs==1);
    path->enter(Host::clockNs);
    unsigned count=0;
    while (h.windowState==6 || h.windowState==8) {
        assert(count<9 && Host::windowJobs==count+1 && h.windowNext>Host::clockNs);
        assert(Host::dueTicks==Host::uptime+h.windowNext-Host::clockNs);
        Host::clockNs=h.windowNext+(count==7 ? drift : 0);
        turns[count++]=Host::clockNs;
        assert(h.windowState==(count==9 ? 8u : 6u));
        // Lose association after the timer was queued; neither this
        // callback nor a duplicate after rejoining may schedule work.
        auto lost=h;
        Host::active=&lost;
        lost.mainCall=&lost;
        lost.windowCall=&lost.windowState;
        lost.associated=0;
        Host::peerWindowFired(&lost,nullptr);
        lost.associated=1;
        Host::peerWindowFired(&lost,nullptr);
        assert(lost.windowState==7 && Host::windowJobs==count && Host::scheduled==count-1);
        auto overdue=h;
        Host::active=&overdue;
        overdue.mainCall=&overdue;
        overdue.windowCall=&overdue.windowState;
        Host::clockNs=(count==9 ? h.windowNext+3*Host::peerStepNs : h.windowLatest)+1;
        Host::peerWindowFired(&overdue,nullptr);
        assert(overdue.windowState==7 && Host::windowJobs==count && Host::scheduled==count-1);
        Host::clockNs=turns[count-1];
        Host::active=&h;
        Host::peerWindowFired(&h,nullptr);
        assert(Host::scheduled==count && !h.peerRenew.watch.boundary.generation);
    }
    assert(count==9 && h.windowState==7 && Host::clockNs==h.windowOpening+drift);
    assert(Host::clockNs==turns[7]+Host::peerStepNs);
    assert(!Host::peerFollowTurn(turns[7],h.windowLatest,h.windowNext));
    assert(!Host::peerFollowTurn(h.windowLatest+1,h.windowLatest,h.windowLatest+2000000));
    assert(!Host::peerFollowTurn(UINT64_MAX-1,UINT64_MAX,UINT64_MAX));
    assert(!Host::peerFollowCurrent(h.windowNext,h.windowNext,h.windowNext));
    assert(!Host::peerFollowCurrent(h.windowNext-1,h.windowNext,h.windowNext+1));
    assert(turns[0]==h.windowOpening-Host::localPeriodNs);
    assert(turns[1]==h.windowOpening-8000000 && turns[2]==h.windowOpening-3000000);
    Host::peerWindowFired(&h,nullptr);
    Host::peerWindowSchedule(&h,h.windowToken,turns[0],h.windowOpening,h.windowLatest);
    assert(Host::windowJobs==count && Host::scheduled==count);
    Host::windowJobs=0;
    path->leave(count);
    return count;
}

extern "C" void peer_handoff_clock_checks(void) {
    auto &h=path->host;
    auto &p=h.peerRenew;
    auto &s=p.prediction;
    const auto stamp=*Host::workerNow;
    const auto lease=h.windowClock;
    const auto link=h.linkGeneration;
    const auto phase=s.target.phase;
    const auto control=p.change.phase;
    assert(!Host::active && phase==OrchardPredictArmed && control==OrchardChangeIdle);
    orchard_local_tick sample{};
    assert(Host::readLocalSchedule(&h,&sample) && sample.ordinal==65540 && sample.generation==79);
    for (unsigned i=0;i<14;++i) {
        switch (i) {
        case 0: ++h.linkGeneration; break;
        case 1: h.associated=0; break;
        case 2: h.published=0; break;
        case 3: h.closing=true; break;
        case 4: h.windowClock.expires_ns=stamp; break;
        case 5: h.windowSample=stamp+1; break;
        case 6: h.windowClock.generation=0; break;
        case 7: ++h.windowClock.binding.association; break;
        case 8: ++h.windowClock.probe; break;
        case 9: s.target.phase=OrchardPredictRetired; break;
        case 10: p.change.phase=OrchardChangeQueued; break;
        case 11: s.local.retired=1; break;
        case 12: s.calibration.consumed=0; break;
        case 13: s.bracketed=0; break;
        }
        orchard_local_tick out{};
        assert(!Host::readLocalSchedule(&h,&out) && !out.generation && !out.ordinal);
        h.linkGeneration=link;
        h.associated=h.published=1;
        h.closing=false;
        h.windowClock=lease;
        h.windowSample=stamp;
        s.target.phase=phase;
        p.change.phase=control;
        s.local.retired=0;
        s.calibration.consumed=s.bracketed=1;
    }
    assert(Host::readLocalSchedule(&h,&sample) && sample.ordinal==65540);
    const auto max=UINT64_MAX;
    assert(Host::peerOrdinal(0,1,1,max,1)==0);
    assert(Host::peerOrdinal(max-2,1,1,max,1+Host::localPeriodNs)==max-1);
    assert(Host::peerOrdinal(max-1,1,1,max,1+Host::localPeriodNs)==max);
    assert(Host::peerOrdinal(1,1,1,max,max)==max);
    assert(Host::peerOrdinal(1,1,3,max,2)==max);
    std::puts("Controller clock: 17 invalid bindings, 14 stale readings, no late output.");
}

// Synthetic NXP timestamp records. Keep each event independent of the
// timing and contents of the action being dated.
static orchard_timed_receipt eventRecord(const orchard_cross_event &e) {
    orchard_timed_receipt r{e.binding,e.serial,e.generation,e.era_ns,e.before_ns,e.after_ns,{}};
    const t_u64 period=e.stamp.period_ns;
    const bool micros=period>((t_u64)1<<32);
    const t_u64 tick=(e.stamp.early_ns+100)/(micros ? 1000 : 1);
    for (unsigned j=0;j<8;++j) r.timestamp[j]=t_u8(tick>>(8*j));
    r.timestamp[8]=micros ? 1 : 100;
    r.timestamp[10]=micros ? 1 : 2;
    r.timestamp[11]=period ? 3 : 2;
    return r;
}

extern "C" void peer_handoff_receipts(t_u64 stamp,unsigned window,
                                      const orchard_cross_event *left,const orchard_cross_event *right) {
    path->enter(stamp);
    auto &owner=path->card.owner;
    auto &renew=path->host.peerRenew;
    auto &s=renew.prediction;
    orchard_station_receipts proof{stationID,peerID,renew.token,window,
                                   {eventRecord(*left),eventRecord(*right)}};
    assert(s.target.phase==OrchardPredictReceived);
    if (!s.bracketed) {
        assert(!owner.receipts(proof) && s.target.phase==OrchardPredictReceived);
        path->leave(0);
        return;
    }
    const auto prior=s.last_ns;
    for (unsigned i=0;i<20;++i) {
        auto bad=proof;
        auto &x=bad.events[0];
        auto &y=bad.events[1];
        switch (i) {
        case 0: ++bad.station; break;
        case 1: ++bad.peer; break;
        case 2: ++bad.probe; break;
        case 3: bad.window=3-window; break;
        case 4: ++x.binding.epoch[1]; break;
        case 5: ++y.binding.association; break;
        case 6: ++x.binding.remote[2]; break;
        case 7: y.timestamp[8]=0; break;
        case 8: x.timestamp[10]|=0x10; break;
        case 9: y.timestamp[11]|=4; break;
        case 10: ++x.era_ns; break;
        case 11: ++x.generation; break;
        case 12: y.serial=x.serial; break;
        case 13: x.serial=s.cross_serial; break;
        case 14: x.before_ns=s.anchors[window-1].io[0].sample.after_ns; break;
        case 15: y.before_ns=x.after_ns; break;
        case 16: y.after_ns=stamp+1; break;
        case 17: y.timestamp[11]^=1; break;
        case 18: Host::clockNs=prior-1; break;
        case 19: path->card.work.gate=false; break;
        }
        assert(!owner.receipts(bad) && s.target.phase==OrchardPredictReceived);
        assert(s.last_ns==prior && !Host::scheduled);
        path->card.work.gate=true;
        Host::clockNs=stamp;
    }
    assert(owner.receipts(proof) && !owner.receipts(proof));
    memset(&proof,0,sizeof(proof));
    assert(s.target.phase==OrchardPredictTrail && s.last_ns==stamp);
    assert(s.witnesses[0].serial==left->serial && s.witnesses[1].serial==right->serial);
    path->leave(1);
}

extern "C" void peer_handoff_confirm(t_u64 stamp,unsigned window,
                                      const orchard_rx_latch *left,const orchard_rx_latch *right) {
    path->enter(stamp);
    auto &owner=path->card.owner;
    auto &renew=path->host.peerRenew;
    orchard_confirmation proof{stationID,peerID,renew.token,window,*left,*right};
    for (unsigned i=0;i<9;++i) {
        auto bad=proof;
        switch (i) {
        case 0: ++bad.station; break;
        case 1: ++bad.peer; break;
        case 2: ++bad.probe; break;
        case 3: bad.window=3-window; break;
        case 4: ++bad.left.binding.epoch[1]; break;
        case 5: ++bad.right.binding.association; break;
        case 6: bad.left.binding.remote[4]^=2; bad.right.binding=bad.left.binding; break;
        case 7: bad.window=0; break;
        case 8: Host::clockNs=renew.prediction.last_ns-1; break;
        }
        assert(!owner.confirm(bad) && renew.prediction.target.phase==OrchardPredictReceived);
        Host::clockNs=stamp;
    }
    if (renew.prediction.bracketed) {
        assert(!owner.confirm(proof) && renew.prediction.target.phase==OrchardPredictReceived);
        path->leave(0);
        return;
    }
    assert(owner.confirm(proof) && !owner.confirm(proof));
    memset(&proof,0,sizeof(proof));
    path->leave(1);
}

extern "C" void peer_handoff_offer(t_u64 stamp,const orchard_sync_request *record) {
    path->enter(stamp);
    auto &owner=path->card.owner;
    assert(path->committed<6);
    auto &op=path->updates[path->committed];
    auto input=*record;
    assert(owner.submit(op,input));
    memset(&input,0,sizeof(input));
    assert(owner.complete(op)==Result::waiting);
    orchard_sync_request out{};
    assert(!owner.read(record->key,out));
    path->leave(1);
}

extern "C" void peer_handoff_finish(t_u64 stamp) {
    path->enter(stamp);
    auto &owner=path->card.owner;
    auto &op=path->updates[path->committed++];
    assert(owner.complete(op)==Result::applied);
    assert(owner.complete(op)==Result::invalid && !owner.abandon(op));
    path->leave(0);
}

extern "C" void peer_handoff_read(t_u64 stamp,const orchard_sync_request *expected) {
    path->enter(stamp);
    orchard_sync_request out{};
    assert(path->card.owner.read(expected->key,out));
    assert(out.key==expected->key && out.count==expected->count &&
           !memcmp(out.bytes,expected->bytes,sizeof(out.bytes)));
    ++path->read;
    path->leave(0);
}

extern "C" uint64_t peer_handoff_groups(t_u64 stamp,const orchard_groups *list) {
    path->enter(stamp);
    auto &port=path->port();
    auto &ops=port.peer->ops;
    auto &registration=port.peer->binding;
    assert(port.accepted && port.published() && ops.host==&path->host && ops.groups && list);
    path->card.work.gate=false;
    uint64_t rev=0;
    auto stale=registration;
    ++stale.sampled_ns;
    assert(!ops.groups(ops.host,stale,nullptr,rev) && !rev);
    assert(!ops.groups(ops.host,registration,list,rev));
    assert(ops.groups(ops.host,registration,nullptr,rev) && rev);
    assert(!ops.groups(ops.host,registration,nullptr,rev));
    assert(ops.groups(ops.host,registration,list,rev));
    assert(!ops.groups(ops.host,registration,list,rev));
    path->card.work.gate=true;
    path->leave(1);
    return rev;
}

static bool enqueue_peer_output(t_u64 stamp,const t_u8 *ether,unsigned n,bool first) {
    path->enter(stamp);
    auto &port=path->port();
    auto &ops=port.peer->ops;
    assert(port.accepted && port.published() && ops.output && ops.host==&path->host);
    TestMbuf packet;
    assert(n<=sizeof(packet.bytes));
    packet.n=n;
    memcpy(packet.bytes,ether,n);
    path->card.work.gate=false;
    bool queued=ops.output(ops.host,path->host.peerProbe.result,&packet);
    if (first) assert(!ops.output(ops.host,path->host.peerProbe.result,&packet));
    path->card.work.gate=true;
    memset(packet.bytes,0xcc,n);
    path->leave(first && queued ? 1 : 0);
    return queued;
}

#if defined(ORCHARD_PEER_RX_INFO) && defined(ORCHARD_PEER_BURST)
extern "C" int peer_handoff_overlap(t_u64 stamp,const t_u8 *ether,unsigned n,
                                     void (*run)(),unsigned fail) {
    path->enter(stamp);
    auto &port=path->port();
    auto &ops=port.peer->ops;
    TestMbuf packet;
    assert(port.accepted && port.published() && ops.output && ops.host==&path->host);
    assert(!Host::copyInterrupt && run && n<=sizeof(packet.bytes));
    packet.n=n;
    packet.fail=fail!=0;
    memcpy(packet.bytes,ether,n);
    path->card.work.gate=false;
    Host::copyInterrupt=run;
    const bool accepted=ops.output(ops.host,path->host.peerProbe.result,&packet);
    assert(!Host::copyInterrupt);
    path->card.work.gate=true;
    memset(packet.bytes,0xcc,n);
    path->leave(accepted ? 1 : 0);
    return accepted;
}
#endif

extern "C" void peer_handoff_output(t_u64 stamp,const t_u8 *ether,unsigned n) {
    assert(enqueue_peer_output(stamp,ether,n,true));
}

#ifdef ORCHARD_PEER_PASS
extern "C" int peer_handoff_more(t_u64 stamp,const t_u8 *ether,unsigned n) {
    return enqueue_peer_output(stamp,ether,n,false);
}
#endif

extern "C" int peer_handoff_input(t_u64 stamp,unsigned kind,const orchard_peer_registration *first,
                                   const orchard_peer_frame_copy *f,int (*check)(void *),void *arg,
                                   void (*interrupt)()) {
    assert(path && first==&path->host.peerProbe.result && f==&path->host.peerRenew.incoming && check);
    path->enter(stamp);
    auto &port=path->port();
    auto &ctx=path->host;
    auto &card=path->card;
    assert(port.published() && port.accepted && port.open && !port.busy && !inputFrame);
    inputFault=kind;
    inputFrame=f;
    allocatedPackets=freedPackets=submittedPackets=0;
    onCopy=[]() {
        if (inputFault==6) path->port().peer->inactive=true;
        if (inputFault==7) path->host.associated=0;
        if (inputFault==8) path->port().flags=0;
        if (inputFault==9) ++path->host.linkGeneration;
        if (inputFault==17) path->port().members=false;
    };
    if ((kind>=10 && kind<=13) || kind==20) onCopy=interrupt;
    card.work.gate=false;
    port.members=kind>=16 && kind!=18;
    port.flags=kind==4 ? 0 : IFF_UP;
    port.busy=kind==5;
    auto request=*first;
    if (kind==14) ++request.sampled_ns;
    const bool received=card.owner.input(&ctx,request,f->bytes,f->count,check,arg);
    assert(received==(kind==0 || kind==15 || kind==16 || kind==22));
    assert(allocatedPackets==freedPackets+submittedPackets && submittedPackets==(received || kind==3));
    assert(allocatedPackets==(kind!=1 && kind!=4 && kind!=5 && kind!=14 && kind!=18));
    assert(port.busy==(kind==5));
#ifdef ORCHARD_PEER_REPLY
    assert(!port.delivering);
#endif
    port.busy=false;
    port.flags=0;
    port.members=false;
    port.peer->inactive=false;
    ctx.associated=1;
    ctx.linkGeneration=t_u32(first->probe);
    card.work.gate=true;
    onCopy=nullptr;
    inputFrame=nullptr;
    path->leave(kind==22);
    return received;
}

extern "C" void peer_handoff_replace(t_u64 stamp,unsigned n) {
    path->enter(stamp);
    auto &p=*path->port().peer;
    p.replaceOnReturn=n&1 ? &stationID : &peerID;
    const auto old=*p.replaceOnReturn;
    auto key=static_cast<orchard_sync_key>(1u<<n);
    orchard_sync_request out{key,17,{0x5a}};
    const auto saved=out;
    assert(!path->card.owner.read(key,out) && !memcmp(&out,&saved,sizeof(out)));
    assert(*p.replaceOnReturn==old+1 && !path->host.peerRenew.publication.state);
    *p.replaceOnReturn=old;
    p.replaceOnReturn=nullptr;
    path->leave(1);
}

extern "C" void peer_handoff_stop(t_u64 stamp,unsigned committed,unsigned read) {
    path->enter(stamp);
    auto &c=path->card;
    for (unsigned key=1;key<=OrchardSyncSequence;key<<=1) {
        orchard_sync_request out{};
        assert(!c.owner.read(static_cast<orchard_sync_key>(key),out) && !out.count);
    }
    assert(path->committed==committed && path->read==read);
    using A=OrchardPeerOwner::Advance;
    c.work.gate=false;
    auto stop=[&] { return c.owner.service(&c,&path->host,path->token,true); };
    assert(stop()==A::draining && c.terminations==1);
    unsigned loads=2;
#ifdef ORCHARD_PEER_STANDBY
    if (path->primed) loads+=unsigned(path->host.peerProbe.result.channel!=6);
#endif
    assert(c.cache.loads==loads && !c.cache.bits[4] && !c.cache.bits[3]);
    assert(stop()==A::draining && c.terminations==1);
    auto &p=path->port();
    p.inactive=true;
    p.parent=p.open=p.base=false;
    assert(stop()==A::done && c.wifi==&path->station && path->station.bsd);
    assert(c.work.refs==1 && c.network.refs==1 && c.irq.refs==1);
    path->leave(1);
    if (Host::workerNow) {
#ifdef ORCHARD_PEER_FOLLOW
        Host::following=nullptr;
#endif
        orchard_local_tick out{};
        assert(!Host::readLocalSchedule(&path->host,&out) && !out.generation);
        Host::workerNow=nullptr;
    }
    delete path;
    path=nullptr;
    assert(!objects && !blocks);
}
