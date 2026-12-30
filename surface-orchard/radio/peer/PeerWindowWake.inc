// SPDX-License-Identifier: GPL-2.0-only
// One opening schedule, then at most one independently authorized end.
// The extra call may queue mainCall, never move an existing job later.
static bool peerWindowLive(Context *host,t_ptr token,bool ending) {
    auto &p=host->peerRenew;
    if (token<=3 || token-3>UINT32_MAX || isShuttingDown(host) ||
        !host->mainCall || !host->windowCall || host->windowCall==host->mainCall ||
        __atomic_load_n(&host->linkGeneration,__ATOMIC_ACQUIRE)!=token-3 ||
        !__atomic_load_n(&host->associated,__ATOMIC_ACQUIRE) ||
        !__atomic_load_n(&host->published,__ATOMIC_ACQUIRE) ||
        __atomic_load_n(&host->peerProbe.box.cancelled,__ATOMIC_ACQUIRE) ||
        __atomic_load_n(&p.box.cancelled,__ATOMIC_ACQUIRE)) return false;
    const auto phase=__atomic_load_n(&p.prediction.target.phase,__ATOMIC_ACQUIRE);
    if (ending)
        return phase==OrchardPredictArmed &&
            __atomic_load_n(&p.watch.lease.phase,__ATOMIC_ACQUIRE)==OrchardEndReady &&
            !__atomic_load_n(&p.watch.box.cancelled,__ATOMIC_ACQUIRE);
    // A main turn can own the prediction briefly while deciding to wait.
    return phase==OrchardPredictWaiting || phase==OrchardPredictOwned;
}

// An already synchronized reader needs two main turns straddling an
// edge no more than 1 ms apart. These are opportunities to sample, not
// observations. Use at most 16 early turns and never catch up in a loop.
#include "PeerTurn.hpp"

// windowCall has THREAD_CALL_OPTIONS_ONCE. The MLAN owner schedules the
// first turn. Only that call may then re-arm itself, before kicking main.
// Opening: 0 unused, 1 claimed, 2 queued, 3 in progress or lost, 4 done.
// End: 4 available, 5 claimed, 6 queued, 7 in progress or spent,
// 8 queued for one post-transition turn only.
// Shutdown excludes new admissions and drains both calls twice.
static void peerWindowArm(Context *host,t_u64 now,t_u64 next,bool ending,bool follow=false) {
    uint64_t deadline=0;
    if (next>now) clock_interval_to_deadline(t_u32(next-now),1,&deadline);
    if (!peerWindowLive(host,host->windowToken,ending)) return;
    host->windowNext=next>now ? next : now;
    __atomic_store_n(&host->windowState,follow ? 8u : ending ? 6u : 2u,__ATOMIC_RELEASE);
    if (next>now) thread_call_enter_delayed(host->windowCall,deadline);
    else thread_call_enter(host->windowCall);
}

#ifdef ORCHARD_PEER_FOLLOW
#define ORCHARD_FOLLOW_TIMER 1
// The published radio interval can open before the narrower local one.
// Claim the completed opening timer once; never borrow a window-end call.
static bool followerLive(Context *host) {
    const auto &p=host->peerRenew;
    const auto &s=p.prediction;
    const auto token=host->windowToken;
    return token>3 && token-3<=UINT32_MAX && !isShuttingDown(host) &&
        host->mainCall && host->windowCall && host->mainCall!=host->windowCall &&
        __atomic_load_n(&host->linkGeneration,__ATOMIC_ACQUIRE)==token-3 &&
        __atomic_load_n(&host->associated,__ATOMIC_ACQUIRE) &&
        __atomic_load_n(&host->published,__ATOMIC_ACQUIRE) &&
        !__atomic_load_n(&host->peerProbe.box.cancelled,__ATOMIC_ACQUIRE) &&
        !__atomic_load_n(&p.box.cancelled,__ATOMIC_ACQUIRE) &&
        __atomic_load_n(&s.follow.state,__ATOMIC_ACQUIRE)==OrchardFollowTaken &&
        __atomic_load_n(&s.target.phase,__ATOMIC_ACQUIRE)==OrchardPredictArmed &&
        __atomic_load_n(&p.change.phase,__ATOMIC_ACQUIRE)==OrchardChangeIdle;
}

static bool peerFollowerWake(Context *host,t_ptr token,t_u64 opening,t_u64 latest) {
    t_u32 done=4;
    if (!opening || opening>latest ||
        !__atomic_compare_exchange_n(&host->windowState,&done,9,false,
                                     __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) return false;
    t_u64 now=0;
    if (host->windowToken!=token || !followerLive(host) ||
        host->windowOpening>opening || latest>host->windowLatest ||
        bootTimeCallback(nullptr,&now)!=MLAN_STATUS_SUCCESS || now>latest ||
        latest-now>=16384000 || !followerLive(host)) return false;
    host->windowNext=opening;
    host->windowLatest=latest;
    if (now>=opening) {
        __atomic_store_n(&host->windowState,11u,__ATOMIC_RELEASE);
        return true; // This very turn reaches the normal publisher.
    }
    uint64_t deadline=0;
    clock_interval_to_deadline(t_u32(opening-now),1,&deadline);
    __atomic_store_n(&host->windowState,10u,__ATOMIC_RELEASE);
    thread_call_enter_delayed(host->windowCall,deadline);
    return true;
}
#endif

static void peerWindowFired(thread_call_param_t arg,thread_call_param_t) {
    auto *host=static_cast<Context *>(arg);
    t_u32 armed=__atomic_load_n(&host->windowState,__ATOMIC_ACQUIRE);
#ifdef ORCHARD_PEER_FOLLOW
    if (armed==10) {
        t_u64 stamp=0;
        if (__atomic_compare_exchange_n(&host->windowState,&armed,11,false,
                                        __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE) &&
            followerLive(host) && bootTimeCallback(nullptr,&stamp)==MLAN_STATUS_SUCCESS &&
            stamp>=host->windowNext && stamp<=host->windowLatest && followerLive(host))
            thread_call_enter(host->mainCall);
        return;
    }
#endif
    if (armed!=2 && armed!=6 && armed!=8) return;
    const bool ending=armed!=2,follow=armed==8;
    if (!__atomic_compare_exchange_n(&host->windowState,&armed,ending ? 7u : 3u,false,
                                     __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) return;
    t_u64 now=0;
    const auto token=host->windowToken;
    if (!peerWindowLive(host,token,ending) ||
        bootTimeCallback(nullptr,&now)!=MLAN_STATUS_SUCCESS || now<host->windowNext ||
        (!follow && now>host->windowLatest) || !peerWindowLive(host,token,ending)) return;
    if (follow) {
        if (!peerFollowCurrent(now,host->windowNext,host->peerRenew.watch.lease.clock.expires_ns))
            return;
    } else if (ending && now>=host->windowOpening-peerStepNs) {
        const auto next=peerFollowTurn(now,host->windowLatest,host->peerRenew.watch.lease.clock.expires_ns);
        if (next) peerWindowArm(host,now,next,true,true);
    } else if (now<host->windowOpening) {
        const auto target=host->windowOpening;
        peerWindowArm(host,now,ending ? peerReturnTurn(now,target) : peerNextTurn(now,target),ending);
    } else if (!ending) {
        // Publish completion only after the opening callback is done
        // with the timer fields. Pending, stale and lost turns stay spent.
        __atomic_store_n(&host->windowState,4,__ATOMIC_RELEASE);
    }
    if (peerWindowLive(host,token,ending)) thread_call_enter(host->mainCall);
}

static void peerWindowSchedule(void *context,t_ptr token,t_u64 measured,t_u64 opening,t_u64 latest) {
    auto *host=static_cast<Context *>(context);
    if (!host) return;
    const auto &lease=host->peerRenew.watch.lease;
    const bool ending=__atomic_load_n(&lease.phase,__ATOMIC_ACQUIRE)==OrchardEndReady;
    if (ending && (lease.clock.probe!=token+11 || !lease.clock.edge_ns ||
                   opening!=lease.clock.edge_ns+4*localPeriodNs+peerStepNs ||
                   latest!=opening+peerStepNs || measured<lease.posted_ns ||
                   latest>=lease.clock.expires_ns)) return;
    t_u32 unused=ending ? 4 : 0;
    if (!__atomic_compare_exchange_n(&host->windowState,&unused,unused+1,false,
                                              __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) return;
    t_u64 now=0;
    if (!measured || !opening || opening>latest || latest<measured ||
        latest-measured>=100000000 || !peerWindowLive(host,token,ending) ||
        bootTimeCallback(nullptr,&now)!=MLAN_STATUS_SUCCESS || now<measured || now>latest ||
        !peerWindowLive(host,token,ending)) return;
    host->windowToken=token;
    host->windowOpening=opening;
    host->windowLatest=latest;
    // The predictor uses continuous ns; thread calls use uptime ticks.
    // Convert only the bounded remainder. Never copy an absolute epoch.
    // Only the scheduling MLAN worker inspects the phase owner. Neither
    // the timer nor the network gate can read an ordinal or follow it.
    const auto &s=host->peerRenew.prediction;
    const bool early=s.local.read_local && !s.local.retired && s.calibration.consumed;
    const auto next=ending ? peerReturnTurn(now,opening) : peerNextTurn(now,opening);
    peerWindowArm(host,now,early ? next : opening,ending);
}
