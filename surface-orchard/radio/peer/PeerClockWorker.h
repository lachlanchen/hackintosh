// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerTarget.h"
#if !defined(ORCHARD_HOST_MAILBOX) || !defined(ORCHARD_PEER_CORE)
#error "Isolated peer controller only"
#endif
#include "PeerPrediction.h"
#include "PeerPhase.h"
#ifdef ORCHARD_PEER_LATCH
#include "PeerLatchReply.h"
#endif

/* The host knows only the first registration token and the pinned
 * renewal. Never read MLAN state from that thread. Reserve six IDs for
 * the two address triples before the first clock request. */
static inline int orchard_predict_arm_clock(orchard_probe *p,void *adapter,t_ptr token)
{
    if (!p || !token || token>(t_ptr)-8 ||
        orchard_worker_history(p,adapter,token+3)!=ORCHARD_MATCHED || !p->original ||
        orchard_worker_history(p->original,adapter,token)!=ORCHARD_MATCHED) return 0;
    return orchard_predict_move(&p->prediction,OrchardPredictMeasured,OrchardPredictReading);
}

/* Keep ownership of all clock addresses through adapter teardown. A
 * completion can run under the command lock, including during cancel.
 * It never waits, starts another command or releases the allocation. */
static inline int orchard_predict_clock_return(orchard_probe *p,mlan_adapter *a,
                                                const mlan_ioctl_req *r,mlan_status status)
{
    if (!p || !r) return ORCHARD_FOREIGN;
#ifdef ORCHARD_PEER_LATCH
    const int latched=orchard_latch_complete(p,a,r,status);
    if (latched!=ORCHARD_FOREIGN) return latched;
#endif
    // A late address response belongs to this mailbox even after a stop.
    const int delivered=orchard_mailbox_complete(&p->watch.box,a,r,status);
    if (delivered!=ORCHARD_FOREIGN) return delivered;
    orchard_prediction *s=&p->prediction;
    orchard_clock_pair *pair=MNULL;
    t_u32 slot=0;
    for (unsigned n=0;n<5 && !slot;++n) {
        pair=n==4 ? &p->watch.clocks : n==3 ? &s->local.clocks :
             n ? &s->anchors[n-1] : &s->calibration;
        if (r==&pair->io[0].request) slot=2*n+1;
        if (r==&pair->io[1].request) slot=2*n+2;
    }
    if (!slot) return ORCHARD_FOREIGN;
    if (!a || status==MLAN_STATUS_PENDING ||
        !__atomic_compare_exchange_n(&s->clock_active,&slot,11,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))
        return ORCHARD_STALE;
    const unsigned phase=slot>=7 ? OrchardPredictArmed : slot<=2 ? OrchardPredictReading :
        ((slot&1) ? OrchardPredictLead : OrchardPredictTrail);
    const int accepted=pair->adapter==a && pair->issued==1+((slot-1)&1) &&
        orchard_pair_completed(pair,a->priv[0],r,status);
    if (accepted && (__atomic_load_n(&s->target.phase,__ATOMIC_ACQUIRE)!=phase ||
        __atomic_load_n(&p->box.cancelled,__ATOMIC_ACQUIRE))) orchard_pair_discard(pair);
    __atomic_store_n(&s->clock_active,accepted ? 0 : slot,__ATOMIC_RELEASE);
    return accepted ? ORCHARD_DELIVERED : ORCHARD_STALE;
}

static inline int orchard_predict_clock_owner_free(mlan_adapter *a,const orchard_clock_pair *pair)
{
#ifdef ORCHARD_PEER_FUSION
    t_u32 generation=0;
    if (!a->callbacks.orchard_clock_owner || !a->callbacks.orchard_clock_claims ||
        a->callbacks.orchard_clock_owner(a->pmoal_handle,&generation) ||
        a->callbacks.orchard_clock_claims(a->pmoal_handle,&pair->io[0].request) ||
        a->callbacks.orchard_clock_claims(a->pmoal_handle,&pair->io[1].request)) return 0;
#else
    (void)pair;
#endif
    return a->pmlan_cmd_lock!=MNULL;
}

static inline int orchard_predict_clock_drained(mlan_adapter *a)
{
    return orchard_phase_idle(a,MTRUE);
}

#include "PeerPhaseWorker.h"
#ifdef ORCHARD_PEER_LATCH
#include "PeerLatchWorker.h"
#endif

/* End of the real main loop, outside the command lock. Only a pending
 * command needs process_start; a busy bus or equal time waits for the
 * next independent dispatch rather than spinning on this worker. */
static inline int orchard_worker_clock(mlan_adapter *a)
{
    if (!a || a->mlan_processing!=MTRUE || a->mlan_rx_processing) return 0;
    orchard_probe *p=__atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE);
    if (!p) return 0;
    orchard_prediction *s=&p->prediction;
    const t_u32 phase=__atomic_load_n(&s->target.phase,__ATOMIC_ACQUIRE);
    if (phase==OrchardPredictArmed) return orchard_worker_phase(a,p);
#ifdef ORCHARD_PEER_LATCH
    if (phase==OrchardPredictReceived && s->measure &&
        !__atomic_load_n(&s->clock_active,__ATOMIC_ACQUIRE) &&
        orchard_predict_move(s,phase,OrchardPredictOwned)) return orchard_latch_query(a,p,phase);
#endif
    const int projection=phase==OrchardPredictReading, lead=phase==OrchardPredictLead;
    if ((!projection && !lead && phase!=OrchardPredictTrail) ||
        __atomic_load_n(&s->clock_active,__ATOMIC_ACQUIRE) ||
        !orchard_predict_move(s,phase,OrchardPredictOwned)) return 0;
    if (!p->token || p->token>(t_ptr)-5 || ((!projection || s->cross_serial) && p->token>(t_ptr)-9) ||
        !orchard_predict_time(a,p,lead)) return orchard_predict_publish(s,OrchardPredictRetired);
    if (projection) {
        if (s->count!=2 || !s->confirmed_ns || (s->bracketed && !s->cross_serial))
            return orchard_predict_publish(s,OrchardPredictRetired);
    } else if (!s->bracketed || s->count>=2 || s->confirmed_ns || s->filter.probe!=p->token ||
        __atomic_load_n(&s->filter.phase,__ATOMIC_ACQUIRE)!=OrchardActionOpen ||
        __atomic_load_n(&s->filter.window,__ATOMIC_ACQUIRE)!=s->count+1)
        return orchard_predict_publish(s,OrchardPredictRetired);
    orchard_clock_pair *pair=projection ? &s->calibration : &s->anchors[s->count];
    if (pair->issued>2 || pair->consumed || pair->discard ||
        (!projection && (lead ? pair->issued>1 : !pair->issued)) ||
        !orchard_predict_clock_owner_free(a,pair))
        return orchard_predict_publish(s,OrchardPredictRetired);
    const t_u64 prior=s->count ? s->cross_after : s->registration.sampled_ns;
    if (!orchard_predict_clock_drained(a) ||
        (!projection && s->last_ns<=(lead ? prior : s->witnesses[1].after_ns))) {
        orchard_predict_publish(s,phase);
        return 0;
    }
    mlan_private *sta=a->priv[0];
    const t_ptr sequence=p->token+(projection ? (s->cross_serial ? 7 : 3) : 3+2*s->count);
    const enum orchard_pair_state state=orchard_pair_review(pair,sta,sequence,MTRUE);
    if (state==ORCHARD_PAIR_READY) {
#ifdef ORCHARD_PEER_LATCH
        if (!projection && s->measure && !orchard_latch_aligned(p,pair))
            return orchard_predict_publish(s,OrchardPredictRetired);
#endif
        if (projection) orchard_predict_project_owned(a,p,pair,MTRUE);
        else orchard_predict_cross_owned(a,p,pair,&s->witnesses[0],&s->witnesses[1],MTRUE);
        return 0;
    }
    if (state==ORCHARD_PAIR_WAIT) {
        orchard_predict_publish(s,phase);
        return 0;
    }
    if (state!=ORCHARD_PAIR_DUE || pair->issued>=2)
        return orchard_predict_publish(s,OrchardPredictRetired);
    const unsigned i=pair->issued;
    if (lead && i) {
        const orchard_clock_sample *first=&pair->io[0].sample;
#ifdef ORCHARD_PEER_LATCH
        if (s->measure && first->token==sequence && first->before_ns>prior)
            return orchard_latch_query(a,p,phase);
#endif
        (void)orchard_predict_publish(s,first->token==sequence && first->before_ns>prior ?
            OrchardPredictListening : OrchardPredictRetired);
        return 0;
    }
    orchard_clock_io *io=&pair->io[i];
    if (!orchard_clock_prepare(sta,io,sequence+i,MTRUE) || io->sample.before_ns<s->last_ns ||
        !orchard_predict_clock_owner_free(a,pair) || !orchard_predict_clock_drained(a) ||
        !orchard_predict_time(a,p,lead) || s->last_ns<io->sample.before_ns ||
        s->last_ns-io->sample.before_ns>1000000)
        return orchard_predict_publish(s,OrchardPredictRetired);
    pair->issued=i+1;
    const unsigned active=projection ? i+1 : 3+2*s->count+i;
    if (!orchard_predict_publish(s,phase)) return 0;
    __atomic_store_n(&s->clock_active,active,__ATOMIC_RELEASE);
    if (__atomic_load_n(&s->target.phase,__ATOMIC_ACQUIRE)==phase &&
        !__atomic_load_n(&p->box.cancelled,__ATOMIC_ACQUIRE) &&
        mlan_ioctl(a,&io->request)==MLAN_STATUS_PENDING) return 1;
    orchard_predict_clock_return(p,a,&io->request,MLAN_STATUS_FAILURE);
    orchard_predict_move(s,phase,OrchardPredictRetired);
    return 0;
}
