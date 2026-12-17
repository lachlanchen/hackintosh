// SPDX-License-Identifier: GPL-2.0-only
#pragma once

/* The first two extended windows can already cost most of the 100 ms
 * address check. Observe a new triple while that check is still fresh.
 * Keep it out of the registration, publication and transmit paths. */
static inline int orchard_watch_stop(mlan_adapter *a,orchard_probe *p)
{
    orchard_window_watch *w=&p->watch;
    orchard_mailbox_cancel(&w->box);
    orchard_end_cancel(&w->lease);
    orchard_pair_discard(&w->clocks);
    w->end=(orchard_management_stamp){0};
    w->state=OrchardWatchStopped;
    w->result=(orchard_peer_registration){0};
    w->edge=(orchard_window_edge){0};
    return orchard_phase_stop(a,&p->prediction);
}

static inline int orchard_watch_bound(mlan_adapter *a,orchard_probe *p)
{
    const orchard_prediction *s=&p->prediction;
    const orchard_window_watch *w=&p->watch;
    const orchard_aw_state *aw=&a->orchard_aw;
    t_u8 plan[166]={0},cc[2]={0};
    return !s->local.retired && s->local.read_local && !aw->local.revision &&
        !aw->remote.slot.start_ns && !__atomic_load_n(&p->publication.state,__ATOMIC_ACQUIRE) &&
        !__atomic_load_n(&s->clock_active,__ATOMIC_ACQUIRE) &&
        !__atomic_load_n(&w->box.cancelled,__ATOMIC_ACQUIRE) &&
        w->edge.revision && w->edge.revision==aw->latest && w->edge.policy==aw->policy &&
        w->edge.generation && w->edge.ordinal<=~(t_u64)0-4 &&
        w->edge.value.channel==s->peer.channel && s->peer.channel<sizeof(plan) &&
        orchard_radio_plan(a,plan,cc)==1 && plan[s->peer.channel]==1 &&
        !__builtin_memcmp(s->local.proof.country,cc,sizeof(cc)) && orchard_phase_bound(a,p) &&
        orchard_registration_same(&p->result,&s->registration) &&
        orchard_aw_same_peer(&s->target.grant.peer,&s->peer) &&
        !__builtin_memcmp(w->edge.value.master,s->target.grant.master,6);
}

/* Never return this sample to the owner of the virtual port. Only a
 * later observation on this same worker may use it to date the end. */
static inline int orchard_watch_current(mlan_adapter *a,orchard_probe *p)
{
    orchard_window_watch *w=&p->watch;
    const orchard_peer_registration *r=&w->result;
    const orchard_identity *op=&w->reads;
    t_u64 now=0;
    if (w->state!=OrchardWatchMatched || !orchard_watch_bound(a,p) ||
        __atomic_load_n(&w->box.active,__ATOMIC_ACQUIRE) ||
        !orchard_registration_link(&p->result,r) || r->requested_ns!=w->requested_ns ||
        r->requested_ns<p->result.sampled_ns || r->sampled_ns-p->result.requested_ns>=100000000 ||
        p->token>(t_ptr)-16 || r->probe!=p->token+11 || r->probe!=op->token ||
        op->issued!=3 || op->completed!=3 || op->start_ns<r->requested_ns ||
        op->start_ns>r->sampled_ns || !orchard_identity_current(op,a) ||
        !orchard_clock_now(a,&now) || now<r->sampled_ns || now<w->last_ns ||
        now-r->requested_ns>=100000000 || !orchard_watch_bound(a,p)) return 0;
    w->last_ns=now;
    return 1;
}

#include "PeerWindowClose.h"

static inline int orchard_watch_step(mlan_adapter *a,orchard_probe *p)
{
    orchard_window_watch *w=&p->watch;
    if (w->state==OrchardWatchMatched)
        return orchard_watch_current(a,p) ? orchard_end_step(a,p) : orchard_watch_stop(a,p);
    if (w->state!=OrchardWatchReading || __atomic_load_n(&w->box.active,__ATOMIC_ACQUIRE)) return 0;
    orchard_prediction *s=&p->prediction;
    orchard_identity *reads=&w->reads;
    orchard_local_tick tick={0};
    t_u64 now=0;
    /* Reserve first+0..5 for registration, +6..13 for all four
     * clock pairs. The renewed probe token is first+3. */
    if (!orchard_watch_bound(a,p) || w->box.owner!=reads || w->box.finish!=orchard_probe_finish ||
        p->token>(t_ptr)-16 || reads->discard || reads->issued!=reads->completed ||
        reads->issued>3 || !s->local.read_local(s->local.context,&tick) ||
        !orchard_aw_same_peer(&tick.binding,&s->peer) || tick.policy!=w->edge.policy ||
        tick.ordinal!=w->edge.ordinal || tick.generation!=w->edge.generation ||
        __builtin_memcmp(tick.master,w->edge.value.master,6) ||
        !orchard_clock_now(a,&now) || now<w->last_ns || now<p->result.sampled_ns ||
        now-p->result.requested_ns>=100000000 || !orchard_watch_bound(a,p))
        return orchard_watch_stop(a,p);
    if (!orchard_predict_clock_drained(a)) return 0;
    w->last_ns=now;
    const t_ptr token=p->token+11;
    const enum orchard_pair_state status=orchard_identity_overlap(reads,a,token,&w->box,MTRUE,
                                                               p->result.requested_ns,now);
    if (status==ORCHARD_PAIR_SUBMITTED) return 1;
    if (__atomic_load_n(&w->box.cancelled,__ATOMIC_ACQUIRE)) return orchard_watch_stop(a,p);
    if (status==ORCHARD_PAIR_WAIT) return 0;
    if (status!=ORCHARD_PAIR_READY || reads->issued!=3 || reads->completed!=3 ||
        reads->token!=token || reads->start_ns<w->requested_ns || reads->start_ns>now ||
        !orchard_identity_current(reads,a) || !orchard_predict_clock_drained(a) ||
        !orchard_clock_now(a,&now) || now<w->last_ns || now-p->result.requested_ns>=100000000 ||
        !orchard_watch_bound(a,p)) return orchard_watch_stop(a,p);
    orchard_peer_registration r={0};
    r.epoch[0]=reads->epoch[0];
    r.epoch[1]=reads->epoch[1];
    r.association=reads->association;
    r.probe=reads->token;
    r.adapter=(uintptr_t)a;
    r.requested_ns=w->requested_ns;
    r.sampled_ns=now;
    r.channel=reads->channel;
    __builtin_memcpy(r.local,reads->local,sizeof(r.local));
    __builtin_memcpy(r.bssid,reads->bssid,6);
    if (!orchard_registration_link(&p->result,&r)) return orchard_watch_stop(a,p);
    w->result=r;
    w->last_ns=now;
    w->state=OrchardWatchMatched;
    if (!orchard_end_offer(&w->lease,w->requested_ns,now,w->edge.ordinal))
        return orchard_watch_stop(a,p);
    return 0;
}

static inline int orchard_watch_begin(mlan_adapter *a,orchard_probe *p)
{
    orchard_window_watch *w=&p->watch;
    orchard_phase_io *io=&p->prediction.local;
    if (w->state!=OrchardWatchRequested || !io->edge.revision || w->reads.issued ||
        !io->proof.stamp || !io->proof.inside_main || io->proof.marks!=4 ||
        io->edge.revision!=a->orchard_aw.local.revision || !orchard_phase_bound(a,p))
        return orchard_watch_stop(a,p);
    w->last_ns=w->requested_ns=io->proof.stamp;
    w->edge=io->edge;
    w->state=OrchardWatchReading;
    orchard_aw_retire_slot(&a->orchard_aw);
    return orchard_watch_step(a,p);
}
