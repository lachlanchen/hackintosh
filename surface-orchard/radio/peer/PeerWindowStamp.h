// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerCrossTime.h"

/* Only the fourth phase mark has a complete proof. A watched LOCAL
 * rollover must fall between calibration and both fresh GET_TSF reads.
 * Device and host samples carry independent uncertainties. */
static inline int orchard_window_convert(const orchard_clock_pair *q,const orchard_boundary *b,
                       const orchard_clock_sample *r,t_ptr token,t_u32 ppm,t_u64 now,
                       orchard_management_stamp *stamp)
{
    if (!q || !q->consumed || q->discard || q->issued!=2 ||
        !q->sequence || q->sequence==(t_ptr)-1 || q->sequence!=token ||
        !r->token || r->token>=q->sequence || r->result || r->request ||
        q->io[0].sample.after_ns>=q->io[1].sample.before_ns) return 0;
    t_u64 low[2],high[2];
    for (unsigned i=0;i<2;++i) {
        const orchard_clock_sample *x=&q->io[i].sample;
        if (x->token!=q->sequence+i || x->result || x->request ||
            x->channel!=r->channel || x->after_ns>now ||
            !orchard_cross_interval(r,x,b->lower_ns,b->upper_ns,ppm,&low[i],&high[i]))
            return 0;
    }
    if (low[0]>high[1] || low[1]>high[0]) return 0;
    const t_u64 early=low[0]<low[1] ? low[0] : low[1];
    const t_u64 late=high[0]>high[1] ? high[0] : high[1];
    if (late>=q->io[0].sample.tsf_us || q->io[0].sample.tsf_us>=q->io[1].sample.tsf_us) return 0;
    const orchard_management_stamp measured={r->tsf_us,early,late,q->io[0].sample.tsf_us,0};
    return orchard_management_bound(stamp,&measured);
}

static inline int orchard_window_station(const orchard_local_phase *proof,
                                         orchard_management_stamp *stamp)
{
    return orchard_window_convert(proof->pair,&proof->boundary,&proof->reference,
                                  proof->token,proof->ppm,proof->stamp,stamp);
}

/* Private worker record, not a channel grant or a posted notification.
 * A root claim from one frame cannot fill a gap in the other. */
static inline void orchard_window_observe(mlan_adapter *a,orchard_probe *p)
{
    _Static_assert(sizeof(orchard_window_start)==36 &&
                   __builtin_offsetof(orchard_window_start,start_us)==20 &&
                   __builtin_offsetof(orchard_window_start,version)==24,"AW start ABI");
    orchard_prediction *s=&p->prediction;
    orchard_phase_io *io=&s->local;
    const orchard_local_phase *proof=&io->proof;
    const orchard_local_tick *tick=&proof->initial;
    const orchard_aw_state *state=&a->orchard_aw;
    const orchard_aw_grant *g=&s->target.grant;
    const unsigned index=(unsigned)(tick->ordinal/4%16);
    t_u16 mask=0;
    io->edge=(orchard_window_edge){0};
    if (io->retired || !io->read_local || s->count!=2 || proof->marks!=4 ||
        !proof->inside_main || proof->guard!=4 || proof->target!=g ||
        proof->pair!=&io->clocks || io->clocks.adapter!=a ||
        (tick->ordinal&3) || !tick->policy || tick->policy!=state->policy ||
        tick->policy!=state->local.policy || !state->latest || state->latest!=proof->latest+1 ||
        state->latest!=state->local.revision || (t_u16)tick->ordinal!=state->local.counter ||
        !orchard_aw_same_peer(&tick->binding,&g->peer) ||
        !orchard_aw_same_peer(&state->local.binding,&g->peer) ||
        __builtin_memcmp(tick->master,g->master,6) ||
        !orchard_boundary_current(&proof->boundary,tick->generation,tick->ordinal,tick->policy,
                                  proof->reference.after_ns,g->slot.start_ns) ||
        (t_u16)proof->boundary.ordinal!=s->samples[1].timing.counter ||
        proof->reference.channel!=g->peer.channel || !orchard_phase_bound(a,p) ||
        !orchard_clock_current(a->priv[0],&proof->reference) ||
        !orchard_clock_current(a->priv[0],&io->clocks.io[0].sample) ||
        !orchard_clock_current(a->priv[0],&io->clocks.io[1].sample) ||
        !orchard_local_mask(state->request,sizeof(state->request),g->peer.channel,&mask) ||
        !(mask&(1u<<index))) return;
    for (unsigned i=0;i<2;++i) {
        const orchard_aw_observation *o=&s->samples[i];
        if (!orchard_aw_same_peer(&o->binding,&g->peer) ||
            !orchard_aw_direct_source(&o->timing,&g->peer) ||
            __builtin_memcmp(tick->master,o->timing.master,6) ||
            !(o->timing.home&(1u<<index))) return;
    }
    orchard_management_stamp stamp={0};
    if (!orchard_window_station(proof,&stamp)) return;
    const t_u8 *entry=state->request+12+12*index;
    orchard_window_edge *edge=&io->edge;
    edge->generation=tick->generation;
    edge->ordinal=tick->ordinal;
    edge->policy=tick->policy;
    edge->early=stamp.early;
    edge->late=stamp.late;
    edge->value.sequence=state->local.counter;
    edge->value.role=2;
    __builtin_memcpy(edge->value.master,tick->master,6);
    __builtin_memcpy(edge->value.root,tick->master,6);
    orchard_management_time_be(edge->value.start_us,&stamp);
    edge->value.version=orchard_local_word(entry);
    edge->value.channel=orchard_local_word(entry+4);
    edge->value.flags=orchard_local_word(entry+8);
    edge->revision=state->latest;
}
