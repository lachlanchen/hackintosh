// SPDX-License-Identifier: GPL-2.0-only
// One renewal and one projected window per pinned station. The extra
// call may queue mainCall, but must never move an existing job later.
static bool peerWindowLive(Context *host,t_ptr token) {
    auto &p=host->peerRenew;
    if (token<=3 || token-3>UINT32_MAX || isShuttingDown(host) ||
        !host->mainCall || !host->windowCall || host->windowCall==host->mainCall ||
        __atomic_load_n(&host->linkGeneration,__ATOMIC_ACQUIRE)!=token-3 ||
        !__atomic_load_n(&host->associated,__ATOMIC_ACQUIRE) ||
        !__atomic_load_n(&host->published,__ATOMIC_ACQUIRE) ||
        __atomic_load_n(&host->peerProbe.box.cancelled,__ATOMIC_ACQUIRE) ||
        __atomic_load_n(&p.box.cancelled,__ATOMIC_ACQUIRE)) return false;
    const auto phase=__atomic_load_n(&p.prediction.target.phase,__ATOMIC_ACQUIRE);
    // A main turn can own the prediction briefly while deciding to wait.
    return phase==OrchardPredictWaiting || phase==OrchardPredictOwned;
}

// An already synchronized reader needs two main turns straddling an
// edge no more than 1 ms apart. These are opportunities to sample, not
// observations. Use at most 16 early turns and never catch up in a loop.
#include "PeerTurn.hpp"

// windowCall has THREAD_CALL_OPTIONS_ONCE. The MLAN owner schedules the
// first turn. Only that call may then re-arm itself, before kicking main.
// Shutdown excludes new admissions and drains both calls twice.
static void peerWindowArm(Context *host,t_u64 now,t_u64 next) {
    uint64_t deadline=0;
    if (next>now) clock_interval_to_deadline(t_u32(next-now),1,&deadline);
    if (!peerWindowLive(host,host->windowToken)) return;
    host->windowNext=next>now ? next : now;
    __atomic_store_n(&host->windowState,2,__ATOMIC_RELEASE);
    if (next>now) thread_call_enter_delayed(host->windowCall,deadline);
    else thread_call_enter(host->windowCall);
}

static void peerWindowFired(thread_call_param_t arg,thread_call_param_t) {
    auto *host=static_cast<Context *>(arg);
    t_u32 armed=2;
    if (!__atomic_compare_exchange_n(&host->windowState,&armed,3,false,
                                     __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) return;
    t_u64 now=0;
    const auto token=host->windowToken;
    if (!peerWindowLive(host,token) ||
        bootTimeCallback(nullptr,&now)!=MLAN_STATUS_SUCCESS || now<host->windowNext ||
        now>host->windowLatest || !peerWindowLive(host,token)) return;
    if (now<host->windowOpening)
        peerWindowArm(host,now,peerNextTurn(now,host->windowOpening));
    if (peerWindowLive(host,token)) thread_call_enter(host->mainCall);
}

static void peerWindowSchedule(void *context,t_ptr token,t_u64 measured,t_u64 opening,t_u64 latest) {
    auto *host=static_cast<Context *>(context);
    t_u32 unused=0;
    if (!host || !__atomic_compare_exchange_n(&host->windowState,&unused,1,false,
                                              __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) return;
    t_u64 now=0;
    if (!measured || !opening || opening>latest || latest<measured ||
        latest-measured>=100000000 || !peerWindowLive(host,token) ||
        bootTimeCallback(nullptr,&now)!=MLAN_STATUS_SUCCESS || now<measured || now>latest ||
        !peerWindowLive(host,token)) return;
    host->windowToken=token;
    host->windowOpening=opening;
    host->windowLatest=latest;
    // The predictor uses continuous ns; thread calls use uptime ticks.
    // Convert only the bounded remainder. Never copy an absolute epoch.
    // Only the scheduling MLAN worker inspects the phase owner. Neither
    // the timer nor the network gate can read an ordinal or follow it.
    const auto &s=host->peerRenew.prediction;
    const bool early=s.local.read_local && !s.local.retired && s.calibration.consumed;
    peerWindowArm(host,now,early ? peerNextTurn(now,opening) : opening);
}
