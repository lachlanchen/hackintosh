// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#if !defined(ORCHARD_HOST_MAILBOX) || !defined(ORCHARD_PEER_FIXTURE)
#error "Isolated peer controller only"
#endif
#include "PeerPrediction.h"

/* The host knows only the first registration token and the pinned
 * renewal. Never read MLAN state from that thread. Reserve six IDs for
 * the two address triples before either clock request. */
static inline int orchard_predict_arm_clock(orchard_probe *p,void *adapter,t_ptr token)
{
    if (!p || !token || token>(t_ptr)-8 ||
        orchard_worker_history(p,adapter,token+3)!=ORCHARD_MATCHED || !p->original ||
        orchard_worker_history(p->original,adapter,token)!=ORCHARD_MATCHED) return 0;
    return orchard_predict_move(&p->prediction,OrchardPredictMeasured,OrchardPredictReading);
}

/* Keep ownership of both addresses through adapter teardown. A
 * completion can run under the command lock, including during cancel.
 * It never waits, starts another command or releases the allocation. */
static inline int orchard_predict_clock_return(orchard_probe *p,mlan_adapter *a,
                                                const mlan_ioctl_req *r,mlan_status status)
{
    if (!p || !r) return ORCHARD_FOREIGN;
    orchard_prediction *s=&p->prediction;
    orchard_clock_pair *pair=&s->calibration;
    t_u32 slot=r==&pair->io[0].request ? 1 : r==&pair->io[1].request ? 2 : 0;
    if (!slot) return ORCHARD_FOREIGN;
    if (!a || status==MLAN_STATUS_PENDING ||
        !__atomic_compare_exchange_n(&s->clock_active,&slot,3,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))
        return ORCHARD_STALE;
    const int accepted=pair->adapter==a && pair->issued==slot &&
        orchard_pair_completed(pair,a->priv[0],r,status);
    if (accepted && (__atomic_load_n(&s->target.phase,__ATOMIC_ACQUIRE)!=OrchardPredictReading ||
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
    wlan_request_cmd_lock(a);
    const int ok=orchard_commands_drained(a,MTRUE);
    wlan_release_cmd_lock(a);
    return ok;
}

/* End of the real main loop, outside the command lock. Only a pending
 * command needs process_start; a busy bus or equal time waits for the
 * next independent dispatch rather than spinning on this worker. */
static inline int orchard_worker_clock(mlan_adapter *a)
{
    if (!a || a->mlan_processing!=MTRUE || a->mlan_rx_processing) return 0;
    orchard_probe *p=__atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE);
    if (!p) return 0;
    orchard_prediction *s=&p->prediction;
    if (__atomic_load_n(&s->clock_active,__ATOMIC_ACQUIRE) ||
        !orchard_predict_move(s,OrchardPredictReading,OrchardPredictOwned)) return 0;
    orchard_clock_pair *pair=&s->calibration;
    if (!p->token || p->token>(t_ptr)-5 || !orchard_predict_mark(a,p) || s->count!=2 ||
        !s->confirmed_ns || pair->issued>2 || pair->consumed || pair->discard ||
        !orchard_predict_clock_owner_free(a,pair))
        return orchard_predict_publish(s,OrchardPredictRetired);
    if (!orchard_predict_clock_drained(a)) {
        orchard_predict_publish(s,OrchardPredictReading);
        return 0;
    }
    mlan_private *sta=a->priv[0];
    if (s->cross_serial && p->token>(t_ptr)-9)
        return orchard_predict_publish(s,OrchardPredictRetired);
    const t_ptr sequence=p->token+(s->cross_serial ? 7 : 3);
    const enum orchard_pair_state state=orchard_pair_review(pair,sta,sequence,MTRUE);
    if (state==ORCHARD_PAIR_READY) {
        orchard_predict_project_owned(a,p,pair,MTRUE);
        return 0;
    }
    if (state==ORCHARD_PAIR_WAIT) {
        orchard_predict_publish(s,OrchardPredictReading);
        return 0;
    }
    if (state!=ORCHARD_PAIR_DUE || pair->issued>=2)
        return orchard_predict_publish(s,OrchardPredictRetired);
    const unsigned i=pair->issued;
    orchard_clock_io *io=&pair->io[i];
    if (!orchard_clock_prepare(sta,io,sequence+i,MTRUE) || io->sample.before_ns<s->last_ns ||
        !orchard_predict_clock_owner_free(a,pair) || !orchard_predict_clock_drained(a) ||
        !orchard_predict_mark(a,p) || s->last_ns<io->sample.before_ns ||
        s->last_ns-io->sample.before_ns>1000000)
        return orchard_predict_publish(s,OrchardPredictRetired);
    pair->issued=i+1;
    if (!orchard_predict_publish(s,OrchardPredictReading)) return 0;
    __atomic_store_n(&s->clock_active,i+1,__ATOMIC_RELEASE);
    if (__atomic_load_n(&s->target.phase,__ATOMIC_ACQUIRE)==OrchardPredictReading &&
        !__atomic_load_n(&p->box.cancelled,__ATOMIC_ACQUIRE) &&
        mlan_ioctl(a,&io->request)==MLAN_STATUS_PENDING) return 1;
    orchard_predict_clock_return(p,a,&io->request,MLAN_STATUS_FAILURE);
    orchard_predict_move(s,OrchardPredictReading,OrchardPredictRetired);
    return 0;
}
