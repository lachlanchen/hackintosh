// SPDX-License-Identifier: GPL-2.0-only
#pragma once

/* Included after the address watcher. This evidence stays with the
 * main worker: the Apple event also needs real counters, a live peer
 * interface and a confirmed handoff. Never synthesize those fields. */
static inline int orchard_end_stamp(mlan_adapter *a,orchard_probe *p)
{
    const orchard_phase_io *io=&p->prediction.local;
    orchard_window_watch *w=&p->watch;
    const orchard_window_edge *edge=&w->edge;
    const orchard_clock_sample *reference=&io->clocks.io[1].sample;
    orchard_clock_pair *pair=&w->clocks;
    const t_u32 ppm=io->proof.ppm;
    orchard_management_stamp end={0};
    if (!io->clocks.consumed || io->clocks.discard || io->proof.marks!=4 ||
        io->proof.pair!=&io->clocks || io->proof.stamp!=w->requested_ns ||
        !edge->early || edge->early>edge->late || edge->late-edge->early>1000 ||
        io->edge.revision!=edge->revision || edge->generation!=io->proof.boundary.generation ||
        reference->channel!=edge->value.channel || reference->token!=io->proof.token+1 ||
        reference->after_ns>w->requested_ns || !orchard_clock_current(a->priv[0],reference) ||
        !orchard_clock_current(a->priv[0],&pair->io[0].sample) ||
        !orchard_clock_current(a->priv[0],&pair->io[1].sample) ||
        pair->adapter!=a || pair->consumed || !ppm || ppm>1000) return 0;
    pair->consumed=1;
    if (!orchard_window_convert(pair,&w->boundary,reference,p->token+14,ppm,w->last_ns,&end) ||
        end.early<=edge->late || (edge->early>>32)!=(end.late>>32)) return 0;

    // Require the measured duration to overlap four local 16 TU windows.
    // Compare full microseconds; the native end check cannot span a wrap.
    const t_u64 group=65536000;
    if (end.late-edge->early+1<orchard_cross_floor(group,ppm) ||
        end.early-edge->late>1+orchard_cross_ceil(group,ppm)) return 0;
    const t_u32 start=(t_u32)(edge->early+(edge->late-edge->early)/2);
    for (unsigned i=0;i<4;++i)
        if (edge->value.start_us[i]!=(t_u8)(start>>(24-8*i))) return 0;
    const t_u32 stop=orchard_management_tsf(&end);
    if (stop<=start || (stop-start)/1024<63 || (stop-start)/1024>65 ||
        !orchard_watch_current(a,p) || w->last_ns>=w->lease.clock.expires_ns ||
        __atomic_load_n(&w->lease.phase,__ATOMIC_ACQUIRE)!=OrchardEndReady) return 0;
    w->end=end;
    return 1;
}

/* Observe ordinal +3 and +4 on different main-loop turns. The supplied
 * boundary time is a consistency check and a wake target, not evidence
 * that the ordinal ever advanced. A late first turn loses the sample. */
static inline int orchard_end_step(mlan_adapter *a,orchard_probe *p)
{
    orchard_window_watch *w=&p->watch;
    orchard_prediction *s=&p->prediction;
    orchard_clock_pair *pair=&w->clocks;
    const orchard_end_lease *l=&w->lease;
    const t_u32 phase=__atomic_load_n(&l->phase,__ATOMIC_ACQUIRE);
    if (phase==OrchardEndOffered || phase==OrchardEndWriting) return 0;
    if (phase!=OrchardEndReady || !orchard_watch_current(a,p) || l->ordinal!=w->edge.ordinal ||
        l->requested_ns!=w->requested_ns || l->sampled_ns!=w->result.sampled_ns ||
        l->posted_ns<l->sampled_ns || l->posted_ns>w->last_ns ||
        l->clock.probe!=w->result.probe || l->clock.ordinal!=l->ordinal ||
        l->clock.generation!=w->edge.generation || l->clock.edge_ns>~(t_u64)0-65536000 ||
        w->last_ns>=l->clock.expires_ns || pair->discard)
        return orchard_watch_stop(a,p);
    if (w->end.early) return 0;

    const t_u64 boundary=l->clock.edge_ns+65536000;
    const t_u64 before=w->last_ns;
    // Only a released opening timer can service a second edge. The
    // follow-up turn also allows two adjacent calls to share a tick.
    if (!w->wake_sent && before<boundary) {
        w->wake_sent=1;
        if (s->wake) s->wake(s->wake_context,p->token,before,boundary+500000,boundary+1000000);
    }
    if (before<boundary-16384000) return 0;
    orchard_local_tick tick={0};
    if (!s->local.read_local(s->local.context,&tick) || !orchard_watch_current(a,p) ||
        w->last_ns>=l->clock.expires_ns || !orchard_aw_same_peer(&tick.binding,&s->peer) ||
        tick.generation!=w->edge.generation || tick.policy!=w->edge.policy ||
        __builtin_memcmp(tick.master,w->edge.value.master,6) ||
        (!w->boundary.generation && tick.ordinal!=l->ordinal+3) ||
        !orchard_boundary_read(&w->boundary,tick.generation,tick.ordinal,tick.policy,before,w->last_ns))
        return orchard_watch_stop(a,p);
    if (!w->boundary.upper_ns) return w->last_ns<boundary ? 0 : orchard_watch_stop(a,p);
    if (w->boundary.lower_ns>=boundary || w->boundary.upper_ns<boundary ||
        w->boundary.ordinal!=l->ordinal+3 || tick.ordinal!=l->ordinal+4 ||
        !orchard_predict_clock_owner_free(a,pair))
        return orchard_watch_stop(a,p);
    // A station callback can run just after the rollover, ahead of the
    // scheduled follow-up. Leave room for 1000 ppm over 131.072 ms and
    // outward us rounding. The final two-sided conversion still decides.
    if ((!pair->issued && w->last_ns-w->boundary.upper_ns<OrchardEndMarginNs) ||
        !orchard_predict_clock_drained(a)) return 0;
    const t_ptr sequence=p->token+14;
    mlan_private *sta=a->priv[0];
    const enum orchard_pair_state next=orchard_pair_review(pair,sta,sequence,MTRUE);
    if (next==ORCHARD_PAIR_WAIT) return 0;
    if (next==ORCHARD_PAIR_READY)
        return orchard_end_stamp(a,p) ? 0 : orchard_watch_stop(a,p);
    const unsigned i=pair->issued;
    if (next!=ORCHARD_PAIR_DUE || i>=2) return orchard_watch_stop(a,p);
    orchard_clock_io *op=&pair->io[i];
    if (!orchard_clock_prepare(sta,op,sequence+i,MTRUE)) return orchard_watch_stop(a,p);
    if (op->sample.before_ns<w->last_ns || !orchard_predict_clock_drained(a) ||
        !orchard_predict_clock_owner_free(a,pair) || !orchard_watch_current(a,p) ||
        w->last_ns<op->sample.before_ns || w->last_ns-op->sample.before_ns>1000000 ||
        w->last_ns>=l->clock.expires_ns) {
        (void)orchard_clock_completed(sta,op,&op->request,MLAN_STATUS_FAILURE);
        return orchard_watch_stop(a,p);
    }
    pair->issued=i+1;
    __atomic_store_n(&s->clock_active,9+i,__ATOMIC_RELEASE);
    if (orchard_phase_bound(a,p) && __atomic_load_n(&l->phase,__ATOMIC_ACQUIRE)==OrchardEndReady &&
        mlan_ioctl(a,&op->request)==MLAN_STATUS_PENDING) return 1;
    (void)orchard_predict_clock_return(p,a,&op->request,MLAN_STATUS_FAILURE);
    return orchard_watch_stop(a,p);
}
