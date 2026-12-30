// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerTarget.h"
#if !defined(ORCHARD_HOST_MAILBOX) || !defined(ORCHARD_PEER_CORE)
#error "Isolated peer controller only"
#endif

/* Included after the clock owner checks. Only the main worker manipulates
 * this proof. Never free or repurpose either command on cancellation. */
static inline int orchard_phase_stop(mlan_adapter *a,orchard_prediction *s)
{
    orchard_phase_io *local=&s->local;
    local->retired=1;
    local->edge=(orchard_window_edge){0};
    orchard_pair_discard(&local->clocks);
    if (__atomic_load_n(&a->orchard_aw.prediction,__ATOMIC_ACQUIRE)==&s->target &&
        local->proof.target && a->orchard_aw.local.revision==local->proof.latest+1)
        orchard_aw_retire_slot(&a->orchard_aw);
    return 0;
}

static inline int orchard_phase_bound(mlan_adapter *a,orchard_probe *p)
{
    orchard_prediction *s=&p->prediction;
    orchard_aw_state *aw=&a->orchard_aw;
    const orchard_aw_grant *g=&s->target.grant;
    return orchard_worker_pair(p,a) && a->mlan_processing==MTRUE && !a->mlan_rx_processing &&
        !a->enable_net_mon && !__atomic_load_n(&p->box.cancelled,__ATOMIC_ACQUIRE) &&
        __atomic_load_n(&aw->prediction,__ATOMIC_ACQUIRE)==&s->target &&
        __atomic_load_n(&aw->change_phase,__ATOMIC_ACQUIRE)==&p->change.phase &&
        orchard_aw_settled(aw) && orchard_aw_configured(&aw->control,g) &&
        !__builtin_memcmp(s->country,a->country_code,sizeof(s->country)) &&
        orchard_home_usable(a,&g->peer,&g->slot);
}

#include "PeerWindowStamp.h"
#include "PeerWindowWatch.h"

/* The four observations are made in different dispatches, not in the
 * completion callback. If the scheduler has not advanced, wait for a
 * separate wake, never spin or submit the second GET speculatively. */
static inline int orchard_worker_phase(mlan_adapter *a,orchard_probe *p)
{
    orchard_prediction *s=&p->prediction;
    orchard_phase_io *io=&s->local;
    orchard_local_phase *proof=&io->proof;
    orchard_clock_pair *q=&io->clocks;
    const orchard_aw_grant *g=&s->target.grant;
    if (io->retired || __atomic_load_n(&s->clock_active,__ATOMIC_ACQUIRE)) return 0;
    if (p->watch.state>=OrchardWatchReading) return orchard_watch_step(a,p);
    if (!io->read_local) return (proof->target || proof->boundary.generation) ? orchard_phase_stop(a,s) : 0;
    if (!proof->target && (!orchard_aw_settled(&a->orchard_aw) ||
        a->orchard_aw.control.seen!=OrchardSyncComplete)) return 0;
    const t_ptr skip=s->cross_serial ? 7 : 3;
    t_u64 now=0;
    if (!p->token || p->token>(t_ptr)-1-skip-3 ||
        s->calibration.sequence!=p->token+skip || q->discard ||
        !orchard_phase_bound(a,p) || !orchard_predict_clock_owner_free(a,q) ||
        !orchard_home_current(a,&g->peer,&g->slot,proof->stamp,&now) ||
        (proof->target && a->orchard_aw.policy!=proof->initial.policy))
        return orchard_phase_stop(a,s);
    if (proof->marks!=4 && !orchard_predict_clock_drained(a)) return 0;
    orchard_local_tick tick={0};
    if (!io->read_local(io->context,&tick) || !orchard_phase_bound(a,p) ||
        !orchard_aw_same_peer(&g->peer,&tick.binding) ||
        __builtin_memcmp(g->master,tick.master,6) || tick.policy!=a->orchard_aw.policy ||
        (proof->target && tick.generation!=proof->initial.generation))
        return orchard_phase_stop(a,s);

    if (proof->marks==4) {
        const orchard_local_aw *held=&a->orchard_aw.local;
        if (held->revision!=proof->latest+1 || held->policy!=tick.policy ||
            !q->consumed || tick.ordinal!=proof->initial.ordinal+(proof->boundary.generation ? 0 : 1) ||
            !orchard_home_current(a,&g->peer,&g->slot,now,&proof->stamp) ||
            held->close_ns<g->slot.worst_ns || proof->stamp>held->close_ns-g->slot.worst_ns)
            return orchard_phase_stop(a,s);
        return 0;
    }

    const t_ptr sequence=p->token+skip+2;
    if (!proof->marks) {
        // Four TU is the largest guard admitted by this profile.
        if (!orchard_phase_begin_on(a,proof,g,&s->calibration,q,sequence,4,s->ppm,&tick,MTRUE))
            return orchard_phase_stop(a,s);
    } else {
        if (proof->marks==2 && !proof->boundary.generation && tick.ordinal==proof->initial.ordinal) {
            if (now<proof->first_start || now-proof->first_start>1000000)
                return orchard_phase_stop(a,s);
            proof->stamp=now;
            return 0;
        }
        if (!orchard_phase_mark(a,proof,&tick)) return orchard_phase_stop(a,s);
        if (!(proof->marks&1)) {
            if (proof->marks==4) {
                orchard_window_observe(a,p);
                if (p->watch.state==OrchardWatchRequested) return orchard_watch_begin(a,p);
            }
#ifdef ORCHARD_PEER_FOLLOW
            if (s->measure && s->follow.resume) {
                const orchard_local_aw *slot=&a->orchard_aw.local;
                const t_u64 close=slot->close_ns<g->slot.end_ns ? slot->close_ns : g->slot.end_ns;
                if (!orchard_follow_owned(a,p) ||
                    (proof->marks==4 && (!slot->revision || close<=g->slot.worst_ns)) ||
                    !s->follow.resume(io->context,p->token,proof->marks/2,
                        proof->marks==4 ? slot->open_ns : 0,
                        proof->marks==4 ? close-g->slot.worst_ns : 0))
                    return orchard_phase_stop(a,s);
                if (proof->marks==4) orchard_follow_note(&s->follow,OrchardSawLocal);
            }
#endif
            return 0;
        }
    }

    const unsigned index=q->issued;
    mlan_private *sta=a->priv[0];
    if (index>=2 || proof->marks!=2*index+1 ||
        !orchard_predict_clock_drained(a) ||
        orchard_pair_review(q,sta,sequence,MTRUE)!=ORCHARD_PAIR_DUE)
        return orchard_phase_stop(a,s);
    orchard_clock_io *op=&q->io[index];
    if (!orchard_clock_prepare(sta,op,sequence+index,MTRUE)) return orchard_phase_stop(a,s);
    if (op->sample.before_ns<proof->stamp || !orchard_predict_clock_owner_free(a,q) ||
        !orchard_predict_clock_drained(a) || !orchard_phase_bound(a,p) ||
        !orchard_home_current(a,&g->peer,&g->slot,op->sample.before_ns,&now) ||
        now-op->sample.before_ns>1000000) {
        // This request has no transport owner yet.
        (void)orchard_clock_completed(sta,op,&op->request,MLAN_STATUS_FAILURE);
        return orchard_phase_stop(a,s);
    }
    q->issued=index+1;
    __atomic_store_n(&s->clock_active,7+index,__ATOMIC_RELEASE);
    if (orchard_phase_bound(a,p) && mlan_ioctl(a,&op->request)==MLAN_STATUS_PENDING) return 1;
    (void)orchard_predict_clock_return(p,a,&op->request,MLAN_STATUS_FAILURE);
    return orchard_phase_stop(a,s);
}
