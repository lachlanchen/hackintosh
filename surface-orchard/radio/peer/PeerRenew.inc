// SPDX-License-Identifier: GPL-2.0-only
// Callers pin Context until after return. No connect-lock acquisition
// on the IO80211 work queue and no callback into the controller here.
#if defined(ORCHARD_PEER_STANDBY) && defined(ORCHARD_PEER_DEVICE)
bool readStandby(Context *host,orchard_peer_standby &out) {
    orchard_peer_standby value{};
    if (!host || isShuttingDown(host) ||
#ifdef ORCHARD_PEER_DEMAND
        __atomic_load_n(&host->peerProbe.box.cancelled,__ATOMIC_ACQUIRE) ||
#endif
        !__atomic_load_n(&host->initComplete,__ATOMIC_ACQUIRE) ||
        !orchard_read_standby(&host->secondary,host->adapter,host,&value) ||
        !__atomic_load_n(&host->initComplete,__ATOMIC_ACQUIRE) || isShuttingDown(host))
        return false;
    out=value;
    return true;
}
#endif

static bool samePeerHost(Context *host,t_ptr generation) {
    return generation && generation<=UINT32_MAX && !isShuttingDown(host) &&
        __atomic_load_n(&host->linkGeneration,__ATOMIC_ACQUIRE)==generation &&
        __atomic_load_n(&host->associated,__ATOMIC_ACQUIRE) &&
        __atomic_load_n(&host->published,__ATOMIC_ACQUIRE);
}

#ifdef ORCHARD_PEER_DEMAND
// Both publishers run on the Apple station gate, as does link publication.
// Never take the connection lock here or touch an MLAN-owned station.
bool offerPeer(Context *host) {
    if (!host || !host->mainCall || isShuttingDown(host)) return false;
    auto &p=host->peerProbe;
    if (__atomic_load_n(&p.box.cancelled,__ATOMIC_ACQUIRE)) return false;
    // A join that preceded publication already started its own timed GET.
    if (__atomic_load_n(&p.armed,__ATOMIC_ACQUIRE)) return true;
    t_u64 idle=0;
    return __atomic_compare_exchange_n(&p.family_ns,&idle,~(t_u64)0,false,
                                       __ATOMIC_RELEASE,__ATOMIC_RELAXED);
}

static bool requestCurrent(Context *host,bool joined,t_ptr token) {
    auto &p=host->peerProbe;
    return !isShuttingDown(host) && !__atomic_load_n(&p.box.cancelled,__ATOMIC_ACQUIRE) &&
        __atomic_load_n(&p.held_token,__ATOMIC_ACQUIRE)==token &&
        (joined ? samePeerHost(host,token) :
         !token && !__atomic_load_n(&p.armed,__ATOMIC_ACQUIRE) &&
         !__atomic_load_n(&host->published,__ATOMIC_ACQUIRE));
}

bool canRequestPeer(Context *host,bool joined) {
    return host && host->mainCall &&
        __atomic_load_n(&host->peerProbe.family_ns,__ATOMIC_ACQUIRE)==~(t_u64)0 &&
        requestCurrent(host,joined,__atomic_load_n(&host->peerProbe.held_token,__ATOMIC_ACQUIRE));
}

bool requestPeer(Context *host,bool joined) {
    if (!canRequestPeer(host,joined)) return false;
    auto &p=host->peerProbe;
    const auto token=__atomic_load_n(&p.held_token,__ATOMIC_ACQUIRE);
    auto current=[&] { return requestCurrent(host,joined,token); };
    t_u64 stamp=0,offer=~(t_u64)0;
    if (!current() || bootTimeCallback(nullptr,&stamp)!=MLAN_STATUS_SUCCESS ||
        !stamp || stamp==offer || (token && stamp<p.held_ns) || !current() ||
        !__atomic_compare_exchange_n(&p.family_ns,&offer,stamp,false,__ATOMIC_RELEASE,__ATOMIC_RELAXED) ||
        !current()) return false;
    if (joined) thread_call_enter(host->mainCall);
    return current();
}
#endif

bool readPeer(Context *host,t_ptr generation,bool fresh,orchard_peer_registration &out) {
    if (!host || !samePeerHost(host,generation)) return false;
    const auto *p=fresh ? &host->peerRenew : &host->peerProbe;
    t_u64 now=0;
    orchard_peer_registration current{};
    if (bootTimeCallback(nullptr,&now)!=MLAN_STATUS_SUCCESS ||
        !orchard_host_probe_read(p,host->adapter,generation+(fresh?3:0),now,&current) ||
        !samePeerHost(host,generation)) return false;
    out=current;
    return true;
}

// Serialized off both work queues after the BSD attachment completed.
bool renewPeer(Context *host,t_ptr generation,t_u64 attached) {
    if (!host || !host->connectLock || !host->mainCall || !attached) return false;
    IOLockLock(host->connectLock);
    const bool armed=samePeerHost(host,generation) &&
        orchard_host_probe_renew(&host->peerRenew,&host->peerProbe,host->adapter,generation,attached);
    IOLockUnlock(host->connectLock);
    if (armed) thread_call_enter(host->mainCall);
    return armed;
}

// Only the first, release-published address record can identify the
// station while BSD attaches. It is not a new observation or airtime.
bool stationPeerCurrent(Context *host,const orchard_peer_registration &initial) {
    const uint64_t token=initial.probe;
    if (!host || token>UINT32_MAX || !samePeerHost(host,token)) return false;
    const auto &first=host->peerProbe;
    const auto &fresh=host->peerRenew;
    return orchard_host_probe_history(&first,host->adapter,token)==ORCHARD_MATCHED &&
        !first.original && initial.adapter==reinterpret_cast<uintptr_t>(host->adapter) &&
        orchard_registration_same(&initial,&first.result) &&
        initial.sampled_ns==first.result.sampled_ns &&
        !__atomic_load_n(&fresh.box.cancelled,__ATOMIC_ACQUIRE) &&
        __atomic_load_n(&fresh.observation,__ATOMIC_ACQUIRE)!=ORCHARD_REJECTED &&
        orchard_host_probe_history(&first,host->adapter,token)==ORCHARD_MATCHED &&
        samePeerHost(host,token);
}

static bool samePeerPair(Context *host,const orchard_peer_registration &initial) {
    if (!stationPeerCurrent(host,initial)) return false;
    const auto &fresh=host->peerRenew;
    return orchard_host_probe_history(&fresh,host->adapter,initial.probe+3)==ORCHARD_MATCHED &&
        fresh.original==&host->peerProbe &&
        orchard_registration_renewed(&initial,&fresh.result,fresh.bound_ns) &&
        stationPeerCurrent(host,initial);
}

bool inputPeerCurrent(Context *host,const orchard_peer_registration &initial) {
    return samePeerPair(host,initial);
}

#ifdef ORCHARD_PEER_IDLE_QUERY
// A qualified address pair is not a timing agreement. Only consult
// release-published fields: MLAN owns the rest of the prediction.
bool peerSyncIdle(Context *host,const orchard_peer_registration &initial) {
    if (!samePeerPair(host,initial)) return false;
    const auto &p=host->peerRenew;
    const auto idle=[&] {
        return __atomic_load_n(&p.change.phase,__ATOMIC_ACQUIRE)==OrchardChangeUnbound &&
            !__atomic_load_n(&p.change.until_ns,__ATOMIC_ACQUIRE) &&
            __atomic_load_n(&p.publication.state,__ATOMIC_ACQUIRE)==OrchardReplyEmpty &&
            __atomic_load_n(&p.prediction.target.phase,__ATOMIC_ACQUIRE)!=OrchardPredictArmed;
    };
    return idle() && samePeerPair(host,initial) && idle();
}
#endif

// Only immutable registration fields and the phase-protected request
// cross from the Apple work queue. Never follow a live MLAN pointer here.
static bool observationTime(Context *host,const orchard_peer_registration &initial,
                            uint64_t token,uint64_t &now) {
    if (!samePeerPair(host,initial) || !host->mainCall) return false;
    const auto &fresh=host->peerRenew.result;
    return token==fresh.probe && bootTimeCallback(nullptr,&now)==MLAN_STATUS_SUCCESS &&
        now>=fresh.sampled_ns && now-fresh.requested_ns<100000000 && samePeerPair(host,initial);
}

static bool postObservation(Context *host,const orchard_peer_registration &initial,t_u32 next) {
    auto &p=host->peerRenew;
    t_u32 owned=OrchardPredictOwned;
    if (samePeerPair(host,initial) &&
        __atomic_compare_exchange_n(&p.prediction.target.phase,&owned,next,false,
                                    __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) {
        thread_call_enter(host->mainCall);
        if (samePeerPair(host,initial)) return true;
    }
    orchard_host_probe_abort(&p);
    return false;
}

// Called only by the retained network worker after a successful Apple
// CREATE. No user-supplied address or frame can initiate the subscription.
// The original 100 ms deadline also applies when the channel stays quiet.
uint32_t homeTurn(Context *host,uint64_t token,bool first,bool &pending) {
    pending=false;
    if (!host || !samePeerHost(host,token) ||
        orchard_host_probe_history(&host->peerProbe,host->adapter,token)!=ORCHARD_MATCHED) return 0;
    const auto &initial=host->peerProbe.result;
    if (initial.probe!=token || !samePeerPair(host,initial)) return 0;
    const auto &r=host->peerRenew.result;
    auto &s=host->peerRenew.prediction;
    if (first) {
        t_u64 now=0;
        t_u32 off=OrchardPredictOff;
        if (!orchard_home_primary(r.channel) ||
            !observationTime(host,initial,r.probe,now) ||
            !__atomic_compare_exchange_n(&s.target.phase,&off,OrchardPredictOwned,false,
                                         __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) return 0;
        s.peer={};
        __builtin_memcpy(s.peer.epoch,r.epoch,sizeof(r.epoch));
        s.peer.association=r.association;
        s.peer.channel=r.channel;
        __builtin_memcpy(s.peer.local,r.local[1],6);
        s.ppm=1000;
        s.worst_ns=1000000;
        s.bracketed=MTRUE;
#ifdef ORCHARD_PEER_LATCH
        s.measure=MTRUE;
#endif
        s.last_ns=now;
        __atomic_store_n(&s.home,OrchardHomeQueued,__ATOMIC_RELEASE);
        if (!postObservation(host,initial,OrchardPredictQueued)) return 0;
    }
    const auto flags=__atomic_load_n(&s.home,__ATOMIC_ACQUIRE);
    const auto phase=__atomic_load_n(&s.target.phase,__ATOMIC_ACQUIRE);
    const auto filter=__atomic_load_n(&s.filter.phase,__ATOMIC_ACQUIRE);
    if (!flags || !host->mainCall || !samePeerPair(host,initial)) return 0;
    pending=filter!=OrchardActionReleased && filter!=OrchardActionUncertain &&
            !(phase==OrchardPredictRetired && filter==OrchardActionIdle);
    if (pending && !first) thread_call_enter(host->mainCall);
#ifdef ORCHARD_RX_EVIDENCE
#ifdef ORCHARD_HOME_RECEIPTS
    return 0x11000000u|(phase<<20)|(filter<<8)|(flags&255u);
#else
    return 0x11000000u|(phase<<20)|(filter<<8)|flags;
#endif
#else
    return 0x10000000u|(phase<<20)|(filter<<8)|flags;
#endif
}

#ifdef ORCHARD_HOME_RECEIPTS
// Same single-owner lifetime as homeTurn. Copy only class bits, never
// packet metadata or the station clock. A late observer cannot arm RX.
uint32_t homeReceipts(Context *host,uint64_t token) {
    if (!host || !samePeerHost(host,token) || !samePeerPair(host,host->peerProbe.result)) return 0;
    const auto flags=__atomic_load_n(&host->peerRenew.prediction.home,__ATOMIC_ACQUIRE);
#ifdef ORCHARD_RX_QUALITY
    constexpr uint32_t version=0x40000000u;
#else
    constexpr uint32_t version=0x31000000u;
#endif
    return (flags&OrchardHomeOpened) && samePeerHost(host,token) ? version|flags : 0;
}
#endif

#include "PeerTurn.hpp"

static bool localScheduleValid(const orchard_local_schedule &clock,const orchard_observation &request,
                               const orchard_peer_registration &r,t_u64 now) {
    static const t_u8 zero[6]={};
    return clock.generation && clock.watch_group<=1 &&
        clock.station==request.station && clock.peer==request.peer &&
        clock.probe==request.probe && orchard_aw_same_peer(&clock.binding,&request.binding) &&
        !(clock.master[0]&1) && __builtin_memcmp(clock.master,zero,6) &&
        __builtin_memcmp(clock.master,r.local[0],6) && __builtin_memcmp(clock.master,r.local[1],6) &&
        __builtin_memcmp(clock.master,r.bssid,6) &&
        clock.edge_ns && clock.edge_ns<=now && now-clock.edge_ns<localPeriodNs &&
        clock.expires_ns>now && clock.expires_ns-r.requested_ns<=100000000 &&
        clock.ordinal<UINT64_MAX-(clock.expires_ns-clock.edge_ns-1)/localPeriodNs;
}

// MLAN worker only. The callback is fixed here; neither a remote frame nor
// an Apple control supplies a function pointer or a borrowed clock object.
static int readLocalSchedule(void *ctx,orchard_local_tick *out) {
    auto *host=static_cast<Context *>(ctx);
    if (!host || !out || !samePeerPair(host,host->peerProbe.result)) return 0;
    const auto &p=host->peerRenew;
    const auto &s=p.prediction;
    const auto &lease=p.watch.lease;
    const bool end=__atomic_load_n(&lease.phase,__ATOMIC_ACQUIRE)==OrchardEndReady;
    const auto &clock=end ? lease.clock : host->windowClock;
    const auto phase=__atomic_load_n(&s.target.phase,__ATOMIC_ACQUIRE);
    const auto change=__atomic_load_n(&p.change.phase,__ATOMIC_ACQUIRE);
    const bool ready=phase==OrchardPredictArmed && change==OrchardChangeIdle;
    t_u64 now=0;
    if ((!ready && (phase!=OrchardPredictOwned || change!=OrchardChangeUnbound)) ||
        !s.bracketed || !s.calibration.consumed || s.local.retired || s.local.context!=ctx ||
        s.local.read_local!=readLocalSchedule || s.policy>=UINT64_MAX-6 ||
        !clock.generation || clock.probe!=p.token+(end ? 11 : 0) ||
        !orchard_aw_same_peer(&clock.binding,&s.peer) ||
        bootTimeCallback(nullptr,&now)!=MLAN_STATUS_SUCCESS || now<s.last_ns ||
        phase!=__atomic_load_n(&s.target.phase,__ATOMIC_ACQUIRE) ||
        change!=__atomic_load_n(&p.change.phase,__ATOMIC_ACQUIRE) ||
        !samePeerPair(host,host->peerProbe.result) ||
        (end && (!ready || now<lease.posted_ns ||
                 __atomic_load_n(&lease.phase,__ATOMIC_ACQUIRE)!=OrchardEndReady))) return 0;
    const t_u64 ordinal=peerOrdinal(clock.ordinal,clock.edge_ns,host->windowSample,clock.expires_ns,now);
    if (ordinal==UINT64_MAX) return 0;
    // The pre-guard prediction and the six subsequent control commits
    // have different policy numbers. MLAN checks the live number as well.
    out->binding=clock.binding;
    out->generation=clock.generation;
    out->policy=s.policy+(ready ? 6 : 0);
    out->ordinal=ordinal;
    __builtin_memcpy(out->master,clock.master,6);
    host->windowSample=now;
    return 1;
}

bool queueObservation(Context *host,const orchard_peer_registration &initial,
                      const orchard_observation &request,bool bracketed,const orchard_local_schedule *clock) {
    static const uint8_t zero[6]={};
    const auto schedule=clock ? *clock : orchard_local_schedule{};
    const auto &link=request.binding;
    uint64_t now=0;
    if (!request.station || !request.peer || request.station==request.peer ||
        !request.ppm || request.ppm>1000 || !request.worst_ns || request.worst_ns>=16384000 ||
        link.association!=initial.association || link.epoch[0]!=initial.epoch[0] ||
        link.epoch[1]!=initial.epoch[1] || link.channel!=initial.channel ||
        !orchard_home_primary(link.channel) ||
        __builtin_memcmp(link.local,initial.local[1],6) || (link.remote[0]&1) ||
        !__builtin_memcmp(link.remote,zero,6) || !__builtin_memcmp(link.remote,link.local,6) ||
        !__builtin_memcmp(link.remote,initial.local[0],6) || !__builtin_memcmp(link.remote,initial.bssid,6) ||
        !observationTime(host,initial,request.probe,now) ||
        (clock && (!bracketed || !localScheduleValid(schedule,request,host->peerRenew.result,now)))) return false;
    auto &s=host->peerRenew.prediction;
    t_u32 off=OrchardPredictOff;
    if (!__atomic_compare_exchange_n(&s.target.phase,&off,OrchardPredictOwned,false,
                                     __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) return false;
    s.peer=link;
    s.bracketed=bracketed;
    s.ppm=request.ppm;
    s.worst_ns=request.worst_ns;
    s.last_ns=now;
    if (clock) {
        host->windowClock=schedule;
        host->windowSample=now;
        s.local.context=host;
        s.local.read_local=readLocalSchedule;
        if (schedule.watch_group) host->peerRenew.watch.state=OrchardWatchRequested;
    }
    return postObservation(host,initial,OrchardPredictQueued);
}

// Only the retained controller supplying the original clock can renew
// its measurement. Never inspect worker-owned probe or command storage.
bool queueWindowEnd(Context *host,const orchard_peer_registration &initial,
                    const orchard_local_schedule &next) {
    if (!samePeerPair(host,initial) || !host->mainCall) return false;
    auto &p=host->peerRenew;
    auto &l=p.watch.lease;
    const auto active=[&] {
        return __atomic_load_n(&p.prediction.target.phase,__ATOMIC_ACQUIRE)==OrchardPredictArmed &&
            __atomic_load_n(&p.change.phase,__ATOMIC_ACQUIRE)==OrchardChangeIdle &&
            !__atomic_load_n(&p.watch.box.cancelled,__ATOMIC_ACQUIRE) && samePeerPair(host,initial);
    };
    t_u64 now=0;
    if (__atomic_load_n(&l.phase,__ATOMIC_ACQUIRE)!=OrchardEndOffered || !active() ||
        host->windowClock.probe!=p.result.probe ||
        bootTimeCallback(nullptr,&now)!=MLAN_STATUS_SUCCESS ||
        !orchard_end_post(&l,&host->windowClock,&next,now)) return false;
    if (active()) {
        thread_call_enter(host->mainCall);
        if (active()) return true;
    }
    orchard_end_cancel(&l);
    return false;
}

// Reject a late proof without consuming the current window. A loss of
// registration after acceptance is terminal, as for queueConfirmation.
bool queueReceipts(Context *host,const orchard_peer_registration &initial,
                   const orchard_station_receipts &proof) {
    uint64_t now=0;
    if (!proof.station || !proof.peer || proof.station==proof.peer ||
        !proof.window || proof.window>2 || !observationTime(host,initial,proof.probe,now)) return false;
    orchard_cross_event events[2]{};
    for (unsigned i=0;i<2;++i) {
        const auto &v=proof.events[i];
        auto &e=events[i];
        if (!orchard_rx_timestamp(v.timestamp,sizeof(v.timestamp),&e.stamp)) return false;
        const auto period=e.stamp.period_ns;
        if ((period ? v.era_ns%period : v.era_ns) || v.era_ns>UINT64_MAX-e.stamp.late_ns) return false;
        e.binding=v.binding;
        e.serial=v.serial;
        e.generation=v.generation;
        e.era_ns=v.era_ns;
        e.before_ns=v.before_ns;
        e.after_ns=v.after_ns;
    }
    auto &s=host->peerRenew.prediction;
    t_u32 prior=OrchardPredictReceived;
#ifdef ORCHARD_PEER_LATCH
    if (__atomic_load_n(&s.target.phase,__ATOMIC_ACQUIRE)!=prior || s.measure) return false;
#endif
    if (!__atomic_compare_exchange_n(&s.target.phase,&prior,OrchardPredictOwned,false,
                                     __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) return false;
    if (!orchard_witness_ready(&s,proof.window,&events[0],&events[1],now)) {
        t_u32 owned=OrchardPredictOwned;
        (void)__atomic_compare_exchange_n(&s.target.phase,&owned,prior,false,
                                           __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
        return false;
    }
    s.witnesses[0]=events[0];
    s.witnesses[1]=events[1];
    s.last_ns=now;
    return postObservation(host,initial,OrchardPredictTrail);
}

bool queueConfirmation(Context *host,const orchard_peer_registration &initial,
                       const orchard_confirmation &proof) {
    uint64_t now=0;
    if (!proof.station || !proof.peer || proof.station==proof.peer ||
        !proof.window || proof.window>2 || !orchard_aw_same_peer(&proof.left.binding,&proof.right.binding) ||
        !observationTime(host,initial,proof.probe,now)) return false;
    auto &s=host->peerRenew.prediction;
    t_u32 prior=OrchardPredictReceived;
    if (!__atomic_compare_exchange_n(&s.target.phase,&prior,OrchardPredictOwned,false,
                                     __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) return false;
    if (s.bracketed || now<s.last_ns || proof.window!=unsigned(s.count)+1 ||
        !orchard_aw_same_peer(&proof.left.binding,&s.peer)) {
        t_u32 owned=OrchardPredictOwned;
        (void)__atomic_compare_exchange_n(&s.target.phase,&owned,prior,false,
                                           __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
        return false;
    }
    s.latches[0]=proof.left;
    s.latches[1]=proof.right;
    s.last_ns=now;
    return postObservation(host,initial,OrchardPredictLatched);
}

// A single gate may borrow the renewal's second, confirmed action before
// calibration begins. Never read live MLAN fields from the IO80211 gate.
const orchard_management *beginManagement(Context *host,const orchard_peer_registration &initial) {
    if (!samePeerPair(host,initial)) return nullptr;
    auto &s=host->peerRenew.prediction;
    t_u32 measured=OrchardPredictMeasured;
    if (!__atomic_compare_exchange_n(&s.target.phase,&measured,OrchardPredictDelivering,false,
                                      __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) return nullptr;
    return &s.management;
}

bool checkManagement(Context *host,const orchard_peer_registration &initial,
                     orchard_management_stamp &accepted) {
    if (!samePeerPair(host,initial)) return false;
    auto &fresh=host->peerRenew;
    auto &s=fresh.prediction;
    t_u64 now=0;
    if (__atomic_load_n(&s.target.phase,__ATOMIC_ACQUIRE)!=OrchardPredictDelivering ||
        __atomic_load_n(&s.filter.phase,__ATOMIC_ACQUIRE)!=OrchardActionReleased ||
        s.filter.probe!=fresh.token || s.filter.step!=OrchardActionVerify ||
        s.count!=2 || !s.confirmed_ns || !orchard_registration_same(&s.registration,&fresh.result) ||
        s.registration.sampled_ns!=fresh.result.sampled_ns ||
        s.confirmed_ns<fresh.result.sampled_ns || s.peer.channel!=initial.channel ||
        s.peer.association!=initial.association || s.peer.epoch[0]!=initial.epoch[0] ||
        s.peer.epoch[1]!=initial.epoch[1] || __builtin_memcmp(s.peer.local,initial.local[1],6) ||
        s.management.length<=OrchardMgmtHeader+OrchardMgmtAction ||
        s.management.length>sizeof(s.management.bytes) ||
        __builtin_memcmp(s.peer.remote,s.management.bytes+10,6) ||
        bootTimeCallback(nullptr,&now)!=MLAN_STATUS_SUCCESS || now<s.last_ns ||
        now<s.confirmed_ns || now-s.confirmed_ns>=16384000 ||
        now-fresh.result.requested_ns>=100000000) return false;
    const auto &a=s.samples[0];
    const auto &b=s.samples[1];
    const orchard_management_stamp stamp{a.confirmed,b.early,b.late,b.confirmed,b.timing.primary_rate};
    if (!orchard_aw_same_peer(&a.binding,&s.peer) || !orchard_aw_same_peer(&b.binding,&s.peer) ||
        !a.early || a.late<a.early || a.late-a.early>1000 || a.confirmed<a.late ||
        !orchard_management_bound(&accepted,&stamp)) return false;
    s.last_ns=now;
    return samePeerPair(host,initial) &&
        __atomic_load_n(&fresh.change.phase,__ATOMIC_ACQUIRE)==OrchardChangeUnbound &&
        __atomic_load_n(&s.target.phase,__ATOMIC_ACQUIRE)==OrchardPredictDelivering;
}

#if defined(ORCHARD_PEER_FOLLOW) && defined(ORCHARD_PEER_DEVICE) && !defined(ORCHARD_FOLLOW_TIMER)
#error "A follower device without the controller timer cannot start"
#endif
#if defined(ORCHARD_PEER_FOLLOW) && defined(ORCHARD_FOLLOW_TIMER)
uint32_t followHistory(Context *host,uint64_t token) {
    if (!host || !samePeerHost(host,token) || !samePeerPair(host,host->peerProbe.result)) return 0;
    auto &f=host->peerRenew.prediction.follow;
    const auto bits=__atomic_load_n(&f.history,__ATOMIC_ACQUIRE);
    return bits && samePeerHost(host,token) ? 0x51000000u|bits : 0;
}

// A quiet network needs a separate main turn after the six software
// commits and again after the first GET. This is the single MLAN writer.
static int resumeFollower(void *context,uintptr_t token,unsigned index,uint64_t opening,uint64_t latest) {
    auto *host=static_cast<Context *>(context);
    if (!host || !host->mainCall || !samePeerPair(host,host->peerProbe.result)) return 0;
    auto &p=host->peerRenew;
    auto &s=p.prediction;
    if (index>2 || s.follow.resumes!=index || token!=p.token || s.local.context!=context ||
        s.local.read_local!=readLocalSchedule || s.local.retired ||
        s.local.proof.marks!=2*index || s.local.clocks.issued!=index ||
        __atomic_load_n(&s.follow.state,__ATOMIC_ACQUIRE)!=OrchardFollowTaken ||
        __atomic_load_n(&s.target.phase,__ATOMIC_ACQUIRE)!=OrchardPredictArmed ||
        __atomic_load_n(&p.change.phase,__ATOMIC_ACQUIRE)!=OrchardChangeIdle ||
        __atomic_load_n(&s.clock_active,__ATOMIC_ACQUIRE)) return 0;
    ++s.follow.resumes;
    if (index==2) {
        if (!peerFollowerWake(host,token,opening,latest)) return 0;
    } else thread_call_enter(host->mainCall);
    return samePeerPair(host,host->peerProbe.result);
}

// The holder of the gate already owns Delivering. A root announced by
// another station is not eligible. Do not transfer a pointer into MLAN.
bool invitePeer(Context *host,const orchard_peer_registration &initial,uint64_t station,uint64_t peer,
                orchard_follow_source &out) {
    if (!station || !peer || station==peer || out.probe || !samePeerPair(host,initial)) return false;
    auto &fresh=host->peerRenew;
    auto &s=fresh.prediction;
    auto &f=s.follow;
    if (__atomic_load_n(&s.target.phase,__ATOMIC_ACQUIRE)!=OrchardPredictDelivering ||
        __atomic_load_n(&f.state,__ATOMIC_ACQUIRE)!=OrchardFollowEmpty ||
        !s.measure || !s.bracketed || s.cross_serial!=4 || s.count!=2 ||
        !s.clock_generation || !s.confirmed_ns ||
        !orchard_registration_same(&s.registration,&fresh.result) ||
        s.registration.sampled_ns!=fresh.result.sampled_ns) return false;
    for (const auto &edge:s.edges)
        if (__atomic_load_n(&edge.state,__ATOMIC_ACQUIRE)!=OrchardLatchDone) return false;
    for (const auto &action:s.samples)
        if (action.timing.root_claim!=1 || !orchard_aw_same_peer(&s.peer,&action.binding) ||
            __builtin_memcmp(action.timing.master,s.peer.remote,6)) return false;
    orchard_follow_source source{};
    source.probe=fresh.token;
    source.confirmed_ns=s.confirmed_ns;
    __builtin_memcpy(source.master,s.peer.remote,6);
    if (!orchard_follow_live(&source,&fresh.result,s.last_ns) || !peerSyncIdle(host,initial) ||
        __atomic_load_n(&s.target.phase,__ATOMIC_ACQUIRE)!=OrchardPredictDelivering) return false;
    f.source=source;
    if (!orchard_follow_advance(&f,OrchardFollowEmpty,OrchardFollowOffered)) return false;
    if (f.locked && !s.local.context && !s.local.read_local && !s.local.retired &&
        !host->windowClock.generation && !host->windowSample) {
        orchard_local_schedule clock{};
        clock.station=station;
        clock.peer=peer;
        clock.probe=fresh.token;
        clock.generation=s.clock_generation;
        clock.binding=s.peer;
        clock.ordinal=f.ordinal;
        clock.edge_ns=f.start_ns;
        clock.expires_ns=f.start_ns+2*localPeriodNs;
        __builtin_memcpy(clock.master,source.master,6);
        const orchard_observation link{station,peer,fresh.token,s.peer,s.worst_ns,s.ppm};
        if (localScheduleValid(clock,link,fresh.result,s.last_ns)) {
            host->windowClock=clock;
            host->windowSample=s.last_ns;
            s.local.context=host;
            s.local.read_local=readLocalSchedule;
            f.resume=resumeFollower;
        }
    }
    orchard_follow_note(&f,OrchardSawMaster|(f.resume ? OrchardSawPhase : 0));
    out=source;
    return true;
}

#ifdef ORCHARD_PEER_REPEAT
// The gate published plan once. The worker may take or close it, but
// neither side can rewrite it. A repeat never offers, wakes or extends it.
bool repeatPeer(Context *host,const orchard_peer_registration &initial,const orchard_follow_plan *v) {
    if (!host || !v || !peerSyncIdle(host,initial)) return false;
    const auto &p=host->peerRenew;
    const auto &s=p.prediction;
    const auto &f=s.follow;
    const auto waiting=[&] {
        const auto phase=__atomic_load_n(&s.target.phase,__ATOMIC_ACQUIRE);
        return (phase==OrchardPredictDelivering || phase==OrchardPredictReading ||
                phase==OrchardPredictWaiting) &&
            __atomic_load_n(&f.state,__ATOMIC_ACQUIRE)==OrchardFollowReady;
    };
    if (!waiting()) return false;
    const auto &saved=f.plan;
    if (v->source.probe!=saved.source.probe || v->source.confirmed_ns!=saved.source.confirmed_ns ||
        __builtin_memcmp(v->source.master,saved.source.master,sizeof(saved.source.master)) ||
        v->mode!=saved.mode || v->period!=saved.period || v->channel!=saved.channel ||
        __builtin_memcmp(v->slots,saved.slots,sizeof(saved.slots))) return false;
    t_u64 now=0;
    return peerSyncIdle(host,initial) && bootTimeCallback(nullptr,&now)==MLAN_STATUS_SUCCESS &&
        orchard_follow_valid(&f,&p.result,v,now) && waiting();
}
#endif

bool selectPeer(Context *host,const orchard_peer_registration &initial,const orchard_follow_plan *v) {
    if (!host || !samePeerPair(host,initial)) return false;
    auto &fresh=host->peerRenew;
    auto &s=fresh.prediction;
    auto &f=s.follow;
    if (!v) {
        if (orchard_follow_stop(&f)==OrchardFollowTaken)
            orchard_change_cancel(&fresh.change,&fresh.publication);
        return samePeerPair(host,initial);
    }
    // All three states precede acquisition by the worker. The atomic
    // offer decides a race with calibration, never a second command.
    const auto accepting=[&] {
        const auto phase=__atomic_load_n(&s.target.phase,__ATOMIC_ACQUIRE);
        return phase==OrchardPredictDelivering || phase==OrchardPredictReading ||
            phase==OrchardPredictWaiting;
    };
    t_u64 now=0;
    if (!accepting() || !peerSyncIdle(host,initial) ||
        bootTimeCallback(nullptr,&now)!=MLAN_STATUS_SUCCESS ||
        !orchard_follow_offer(&f,&fresh.result,v,now)) return false;
    if (samePeerPair(host,initial)) return true;
    orchard_follow_stop(&f);
    return false;
}
#endif

void endManagement(Context *host) {
    auto &s=host->peerRenew.prediction;
    __builtin_memset(&s.management,0,sizeof(s.management));
    t_u32 held=OrchardPredictDelivering;
    // Disconnect wins. It must never be possible to resurrect a retired slot.
    (void)__atomic_compare_exchange_n(&s.target.phase,&held,OrchardPredictMeasured,false,
                                       __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
}

// Invalidate before copying the BSD list. No firmware access, MLAN locks
// or allocation on the caller's network thread.
bool groupsPeer(Context *host,const orchard_peer_registration &initial,
                const orchard_groups *list,uint64_t &revision) {
    if (!samePeerPair(host,initial) || !host->mainCall) return false;
    auto &queue=host->peerRenew.groups.queue;
    if (!list) {
        if (revision) return false;
        revision=orchard_group_notice(&queue);
    } else {
        if (!orchard_group_post(&queue,revision,list)) return false;
        thread_call_enter(host->mainCall);
    }
    if (samePeerPair(host,initial)) return orchard_group_fresh(&queue,revision);
    orchard_group_close(&queue);
    return false;
}

bool armPeerClock(Context *host,const orchard_peer_registration &initial) {
    if (!host || !host->mainCall || !samePeerPair(host,initial) ||
        !orchard_host_clock_arm(&host->peerRenew,host->adapter,initial.probe)) return false;
    if (samePeerPair(host,initial)) {
        thread_call_enter(host->mainCall);
        if (samePeerPair(host,initial)) return true;
    }
    orchard_host_probe_abort(&host->peerRenew);
    return false;
}

bool outputPeer(Context *host,const orchard_peer_registration &initial,mbuf_t packet) {
    t_u64 now=0;
    if (!packet || !host || !host->mainCall || !samePeerPair(host,initial)) return false;
    const auto n=mbuf_pkthdr_len(packet);
    if (n<OrchardOutMin || n>OrchardOutMax ||
        bootTimeCallback(nullptr,&now)!=MLAN_STATUS_SUCCESS || !samePeerPair(host,initial)) return false;
    auto &p=host->peerRenew;
#ifdef ORCHARD_TX_RECEIPT
    // A second copy must not hide a ready first packet from its only
    // scheduled worker. Pin just the producer, never the consumer. This
    // also prevents replacing the first packet under an in-flight copy.
    auto &q=p.outbox;
#ifdef ORCHARD_TX_OVERLAP
    uint32_t idle=OrchardCopyIdle;
    if (!__atomic_compare_exchange_n(&q.copying,&idle,OrchardCopyOwner,false,
                                     __ATOMIC_ACQUIRE,__ATOMIC_RELAXED)) return false;
#else
    if (__atomic_exchange_n(&q.copying,1,__ATOMIC_ACQUIRE)) return false;
#endif
    struct OutputOwner {
        orchard_outbox &q;
        ~OutputOwner() { __atomic_store_n(&q.copying,0,__ATOMIC_RELEASE); }
    } owner{q};
#endif
    auto *dest=orchard_out_begin(&p.outbox,&p.publication,&p.result,now,unsigned(n));
#ifdef ORCHARD_PEER_BURST
    const bool append=!dest;
#ifdef ORCHARD_TX_RECEIPT
    if (append && __atomic_load_n(&q.state,__ATOMIC_ACQUIRE)==OrchardOutReady) {
        dest=q.scratch;
#ifdef ORCHARD_TX_OVERLAP
        __atomic_store_n(&q.copying,OrchardCopyOpen,__ATOMIC_RELEASE);
#endif
    }
#else
    if (append) dest=orchard_append_begin(&p.outbox,&p.publication,&p.result,now,unsigned(n));
#endif
#endif
    if (!dest) return false;
    const bool copied=!mbuf_copydata(packet,0,n,dest) && samePeerPair(host,initial) &&
        bootTimeCallback(nullptr,&now)==MLAN_STATUS_SUCCESS && samePeerPair(host,initial);
#ifdef ORCHARD_PEER_BURST
#ifdef ORCHARD_TX_RECEIPT
    if (append) {
#ifdef ORCHARD_TX_OVERLAP
        uint32_t open=OrchardCopyOpen;
        if (!__atomic_compare_exchange_n(&q.copying,&open,OrchardCopyOwner,false,
                                         __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) {
            const bool accepted=open==OrchardCopyHeld &&
                orchard_finish_overlap(&q,&p.publication,&p.result,now,unsigned(n),copied);
            __builtin_memset(q.scratch,0,n);
            if (!accepted) return false;
            if (samePeerPair(host,initial)) {
                thread_call_enter(host->mainCall);
                if (samePeerPair(host,initial)) return true;
            }
            orchard_out_close(&q);
            return false;
        }
#endif
        dest=copied ? orchard_append_begin(&q,&p.publication,&p.result,now,unsigned(n)) : nullptr;
        if (dest) __builtin_memcpy(dest,q.scratch,n);
        const bool accepted=dest && orchard_append_commit(&q,&p.publication,&p.result,now,true);
        __builtin_memset(q.scratch,0,n);
        return accepted;
    }
#else
    if (append) return orchard_append_commit(&p.outbox,&p.publication,&p.result,now,copied);
#endif
#endif
    if (!orchard_out_commit(&p.outbox,&p.publication,&p.result,now,copied)) return false;
    if (samePeerPair(host,initial)) {
        thread_call_enter(host->mainCall);
        if (samePeerPair(host,initial)) return true;
    }
    orchard_out_close(&p.outbox);
    return false;
}

bool replyPeer(Context *host,const orchard_peer_registration &initial,orchard_sync_key key,
               uint64_t &serial,orchard_sync_request *out) {
    t_u64 now=0;
    if (!samePeerPair(host,initial)) return false;
    auto &fresh=host->peerRenew;
    return bootTimeCallback(nullptr,&now)==MLAN_STATUS_SUCCESS && samePeerPair(host,initial) &&
        orchard_reply(&fresh.publication,&fresh.result,key,now,&serial,out) && samePeerPair(host,initial);
}

orchard_change_progress peerProgress(Context *host,const orchard_peer_registration &initial,
                                     uint64_t ticket) {
    t_u64 now=0;
    if (!ticket || !samePeerPair(host,initial) ||
        bootTimeCallback(nullptr,&now)!=MLAN_STATUS_SUCCESS || !samePeerPair(host,initial))
        return OrchardChangeInvalid;
    auto &fresh=host->peerRenew;
    auto result=orchard_change_status(&fresh.change,&fresh.result,now,ticket);
    return samePeerPair(host,initial) ? result : OrchardChangeInvalid;
}

// No MLAN locks or waits on the Wi-Fi gate. A null input also withdraws
// the old agreement when a request loses its independent span proof.
bool changePeer(Context *host,const orchard_peer_registration &initial,bool queue,
                uint64_t &ticket,const orchard_sync_request *input) {
    if (!host) return false;
    auto &fresh=host->peerRenew;
    t_u64 now=0;
    uint64_t proof=ticket;
    if (input && host->mainCall && samePeerPair(host,initial) &&
        bootTimeCallback(nullptr,&now)==MLAN_STATUS_SUCCESS && samePeerPair(host,initial)) {
        const int ok=queue ?
            orchard_change_offer(&fresh.change,&fresh.publication,&fresh.result,input,now,&proof) :
            orchard_change_confirm(&fresh.change,&fresh.publication,&fresh.result,input,now,proof);
        if (ok && samePeerPair(host,initial)) {
            if (queue) thread_call_enter(host->mainCall);
            if (samePeerPair(host,initial)) {
                ticket=proof;
                return true;
            }
        }
    }
    orchard_change_cancel(&fresh.change,&fresh.publication);
    orchard_out_close(&fresh.outbox);
    orchard_group_close(&fresh.groups.queue);
    if (host->mainCall && samePeerHost(host,initial.probe)) thread_call_enter(host->mainCall);
    return false;
}
