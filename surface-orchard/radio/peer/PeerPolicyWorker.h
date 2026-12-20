// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#if !defined(ORCHARD_PEER_POLICY) || !defined(ORCHARD_HOST_MAILBOX) || !defined(ORCHARD_PEER_FUSION)
#error "DRCS observation is limited to the paired, mapped worker"
#endif
#include "PeerPolicy.h"
#include "PeerHome.h"
#include "PeerWorker.h"
#ifdef ORCHARD_CHANNEL_MAP
#include "PeerMapReceipts.h"
#include "PeerStationSample.h"
#endif

static inline int orchard_policy_owner(mlan_adapter *a,const orchard_secondary *s,t_u64 *now)
{
    if (!a || a->mlan_processing!=MTRUE ||
        orchard_channel_hint(s,a)!=ORCHARD_BIT_SET || s->host!=a->pmoal_handle ||
        !s->finished || s->failed || !s->notified || s->shared>1 ||
        s->issued!=(s->shared ? 5u : 3u) || s->completed!=s->issued ||
        __atomic_load_n(&s->active,__ATOMIC_ACQUIRE) ||
        __atomic_load_n(&a->orchard_secondary_owner,__ATOMIC_ACQUIRE)!=s ||
        !orchard_policy_ready(a) || !orchard_data_current(a,a->priv[1],s->epoch) ||
        __builtin_memcmp(s->local,a->priv[1]->curr_addr,sizeof(s->local)) ||
        !orchard_clock_now(a,now) || *now<a->orchard_policy.requested_at ||
        *now-a->orchard_policy.requested_at>=3000000000ULL) return 0;

    /* Never compete with a home-channel discovery window or renewal.
     * A retired first address survey is not an active command owner. */
    const t_u32 home=a->priv[0]->curr_bss_params.bss_descriptor.channel;
    const orchard_probe *p=__atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE);
    return !orchard_home_primary(home) && (!p ||
        (!p->original && p->startup==s && p->retired &&
         !__atomic_load_n(&p->box.active,__ATOMIC_ACQUIRE)));
}

/* Intercept only the private GET. The vendor warm-reset path has no
 * IOCTL and must not be counted as (or replaced by) an observation. */
static inline mlan_status orchard_policy_response(mlan_private *sta,const HostCmd_DS_COMMAND *reply,
                                                  mlan_ioctl_req *r)
{
    mlan_adapter *a=sta->adapter;
    orchard_secondary *s=__atomic_load_n(&a->orchard_secondary_owner,__ATOMIC_ACQUIRE);
    orchard_policy_query *q=&a->orchard_policy;
    if (!r && orchard_policy_phase(q)!=ORCHARD_POLICY_PENDING)
        return wlan_ret_multi_chan_policy(sta,reply,r);
    t_u64 now=0;
    if (!s || r!=&q->request || orchard_policy_phase(q)!=ORCHARD_POLICY_PENDING ||
        !orchard_policy_owner(a,s,&now) || now<q->token || now-q->token>=250000000)
        return MLAN_STATUS_FAILURE;
    return orchard_policy_reply(q,sta,reply,r);
}

static inline int orchard_policy_worker(mlan_adapter *a)
{
    if (!a || a->mlan_processing!=MTRUE) return 0;
    orchard_secondary *s=__atomic_load_n(&a->orchard_secondary_owner,__ATOMIC_ACQUIRE);
    orchard_policy_query *q=&a->orchard_policy;
    const unsigned phase=orchard_policy_phase(q);
#ifdef ORCHARD_CHANNEL_MAP
    if (phase==ORCHARD_POLICY_ENABLED || phase==ORCHARD_POLICY_DISABLED) {
        orchard_map_turn(a);
        if (q->measure) return orchard_sample_worker(a);
    }
#endif
#ifdef ORCHARD_VISIT_REHEARSAL
    if (phase==ORCHARD_POLICY_ENABLED || phase==ORCHARD_POLICY_DISABLED) return orchard_visit_poll(a);
#endif
    if (phase!=ORCHARD_POLICY_REQUESTED && phase!=ORCHARD_POLICY_RETURNED) return 0;
    t_u64 now=0;
    unsigned next=ORCHARD_POLICY_REFUSED;
    if (orchard_policy_owner(a,s,&now)) {
        if (!orchard_commands_drained(a,MTRUE)) return 0;
        if (phase==ORCHARD_POLICY_REQUESTED) {
            mlan_ioctl_req *r=orchard_policy_begin(q,a,(t_ptr)now);
            if (r && orchard_channel_hint(s,a)==ORCHARD_BIT_SET) {
                __atomic_store_n(&q->phase,ORCHARD_POLICY_PENDING,__ATOMIC_RELEASE);
                if (mlan_ioctl(a,r)==MLAN_STATUS_PENDING) return 1;
            }
        } else if (now>=q->token && now-q->token<250000000) {
            const unsigned result=orchard_policy_result(q,a,&q->request,q->token,MLAN_STATUS_SUCCESS);
            if (result==ORCHARD_POLICY_ON) next=ORCHARD_POLICY_ENABLED;
            if (result==ORCHARD_POLICY_OFF) next=ORCHARD_POLICY_DISABLED;
        }
    }
#ifdef ORCHARD_CHANNEL_MAP
    if (next==ORCHARD_POLICY_ENABLED || next==ORCHARD_POLICY_DISABLED) {
        q->sample_start=now;
        __atomic_store_n(&q->receipts,ORCHARD_MAP_ARMED,__ATOMIC_RELEASE);
        orchard_sample_begin(a,now);
    }
#endif
    __atomic_store_n(&q->phase,next,__ATOMIC_RELEASE);
#ifdef ORCHARD_CHANNEL_MAP
    // The policy response may be the last interrupt on a quiet station.
    // Dispatch only from the drained worker, never from the completion.
    if (q->measure && (next==ORCHARD_POLICY_ENABLED || next==ORCHARD_POLICY_DISABLED))
        return orchard_sample_worker(a);
#endif
    return 0;
}
