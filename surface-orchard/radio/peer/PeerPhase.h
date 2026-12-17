// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerTimeline.h"
#include "PeerPhaseIO.h"

static inline int orchard_phase_idle(mlan_adapter *a,t_u32 inside_main)
{
    if (!inside_main) return orchard_commands_drained(a,MFALSE);
    if (!a->pmlan_cmd_lock || a->mlan_processing!=MTRUE) return 0;
    wlan_request_cmd_lock(a);
    const int ok=orchard_commands_drained(a,MTRUE);
    wlan_release_cmd_lock(a);
    return ok;
}

/* The timeline owner serializes all four reads with station and policy
 * changes. The prediction and the separate, nonmoving clock pair must
 * stay pinned through command cleanup, even after retirement. */
static inline int orchard_phase_current(mlan_adapter *a,orchard_local_phase *p,
                                         const orchard_local_tick *tick)
{
    const orchard_aw_grant *g=p->target;
    orchard_aw_state *s=&a->orchard_aw;
    t_u8 plan[166]={0},cc[2]={0};
    if (!g || !tick || p->marks>=4 || !tick->generation || !tick->policy ||
        tick->generation!=p->initial.generation || tick->policy!=p->initial.policy ||
        tick->ordinal!=p->initial.ordinal+(p->boundary.generation ? 0 : p->marks/2) ||
        !orchard_aw_same_peer(&tick->binding,&g->peer) ||
        __builtin_memcmp(tick->master,g->master,6) ||
        !orchard_aw_same_peer(&p->saved.peer,&g->peer) ||
        __builtin_memcmp(p->saved.master,g->master,6) ||
        g->slot.start_ns!=p->saved.slot.start_ns || g->slot.end_ns!=p->saved.slot.end_ns ||
        g->slot.worst_ns!=p->saved.slot.worst_ns ||
        __builtin_memcmp(g->slot.bssid,p->saved.slot.bssid,6)) return 0;
#ifdef ORCHARD_HOST_MAILBOX
    const orchard_prediction_slot *bound=__atomic_load_n(&s->prediction,__ATOMIC_ACQUIRE);
    if (bound && g!=&bound->grant) return 0;
#endif
    return !a->mlan_rx_processing && a->mlan_processing==p->inside_main && !a->enable_net_mon &&
        !s->local.revision && p->latest==s->latest &&
        orchard_aw_policy(a,&g->peer)==tick->policy && orchard_aw_configured(&s->control,g) &&
        orchard_home_current(a,&g->peer,&g->slot,p->stamp,&p->stamp) &&
        orchard_phase_idle(a,p->inside_main) &&
        orchard_radio_plan(a,plan,cc)==1 && plan[g->peer.channel]==1 &&
        !__builtin_memcmp(p->country,cc,2) &&
        orchard_aw_policy(a,&g->peer)==tick->policy && p->latest==s->latest;
}

/* Restrict the start to AFTER the latest possible edge. The earliest
 * possible end is one local period after the first sample. Round inward
 * for station quantization and relative oscillator drift. */
static inline int orchard_phase_bounds(t_u64 first,t_u64 last,t_u32 guard,t_u32 ppm,
                                        t_u64 *open,t_u64 *close)
{
    if (!first || last<=first || last-first>=1000 || !guard || guard>4 || !ppm || ppm>1000 ||
        first>~(t_u64)0-16384 || !open || !close || open==close) return 0;
    const t_u32 border=guard*1024u;
    const t_u32 loss=(16384u*ppm+999999u)/1000000u;
    *open=last+1+border+loss;
    *close=first+16384u-border-loss;
    return 1;
}

/* Agreement within the new pair cannot rule out a TSF reset or a jump
 * since the remote projection. Compare each GET to its last calibration. */
static inline int orchard_phase_continuous(const orchard_local_phase *p,
                                            const orchard_clock_sample *x)
{
    t_u64 earliest,latest,other;
    return p->reference.after_ns<x->before_ns && x->tsf_us!=~(t_u64)0 &&
        orchard_clock_bounds(&p->reference,x->tsf_us,p->ppm,&earliest,&other) &&
        orchard_clock_bounds(&p->reference,x->tsf_us+1,p->ppm,&other,&latest) &&
        earliest<=x->after_ns && latest>=x->before_ns;
}

/* Exactly four observations: before and after each GET. A failed read
 * retires the measurement. It neither completes nor frees any command. */
static inline int orchard_phase_mark(mlan_adapter *a,orchard_local_phase *p,
                                      const orchard_local_tick *tick)
{
    if (!p || p->marks>=4) return 0;
    const unsigned n=p->marks;
    orchard_clock_pair *q=p->pair;
    int valid=a && q && !q->discard && !q->consumed && q->issued==(n+1)/2 &&
        orchard_phase_current(a,p,tick);
    if (valid && n) valid=q->adapter==a && q->sequence==p->token;
    const orchard_clock_sample *first=valid ? &q->io[0].sample : MNULL;
    if (valid && n>1) valid=first->token==p->token && first->tsf_us==p->first_us &&
        first->before_ns==p->first_start && first->after_ns==p->first_end;
    if (valid && (n&1)) {
        const orchard_clock_sample *x=&q->io[n/2].sample;
        valid=x->token==p->token+n/2 && !x->request && !x->result && x->tsf_us &&
            x->before_ns>=p->stamp_before && x->before_ns<x->after_ns &&
            x->after_ns<=p->stamp && orchard_clock_current(a->priv[0],x) &&
            orchard_phase_continuous(p,x);
    } else if (valid) {
        p->stamp_before=p->stamp;
        valid=!q->io[n/2].sample.before_ns && !q->io[n/2].request.reserved_1;
    }
    if (valid && n<3) {
        if (n==1) {
            p->first_us=first->tsf_us;
            p->first_start=first->before_ns;
            p->first_end=first->after_ns;
        }
        ++p->marks;
        return 1;
    }
    p->marks=4;
    if (!valid) return 0;
    t_u64 open=0,close=0;
    orchard_home_slot slot;
    const orchard_aw_grant *g=p->target;
    const t_u64 last=q->io[1].sample.tsf_us;
    if (p->boundary.generation) {
        // An edge already observed on the host needs no backwards TSF
        // projection. Use the two GETs strictly as a forward horizon.
        if (last>~(t_u64)0-16384 ||
            !orchard_boundary_current(&p->boundary,tick->generation,tick->ordinal,tick->policy,
                                      p->reference.after_ns,g->slot.start_ns)) return 0;
        open=last+1;
        close=last+16384;
    } else if (!orchard_phase_bounds(q->io[0].sample.tsf_us,last,p->guard,p->ppm,&open,&close)) return 0;
    if (!orchard_pair_project_on(q,a->priv[0],open,close,p->ppm,g->slot.worst_ns,&slot,p->inside_main) ||
        (p->boundary.generation && !orchard_boundary_clip(&p->boundary,p->ppm,&slot)) ||
        !orchard_home_current(a,&g->peer,&g->slot,p->stamp,&p->stamp) ||
        slot.start_ns<=p->stamp || p->latest!=a->orchard_aw.latest ||
        orchard_aw_policy(a,&g->peer)!=p->initial.policy) return 0;
    orchard_local_aw local={0};
    local.binding=p->initial.binding;
    local.revision=p->latest+1;
    local.policy=p->initial.policy;
    local.open_ns=slot.start_ns;
    local.close_ns=slot.end_ns;
    local.counter=(t_u16)tick->ordinal;
    __builtin_memcpy(local.country,p->country,2);
    return orchard_aw_replace(a,g,&local);
}

static inline int orchard_phase_begin_on(mlan_adapter *a,orchard_local_phase *p,
                                       const orchard_aw_grant *g,const orchard_clock_pair *prior,
                                       orchard_clock_pair *q,
                                       t_ptr token,t_u32 guard,t_u32 ppm,
                                       const orchard_local_tick *tick,t_u32 inside_main)
{
    if (!a || !p || p->target || p->marks || !g || g==&a->orchard_aw.remote ||
        (inside_main!=MTRUE && inside_main!=MFALSE) ||
        !prior || prior->adapter!=a || !prior->consumed || prior->discard ||
        prior->issued!=2 || !prior->sequence || prior->sequence>=(t_ptr)-2 ||
        !q || q==prior || q->adapter || q->sequence || token<=prior->sequence+1 ||
        !token || token==(t_ptr)-1 || !guard || guard>4 || !ppm || ppm>1000 ||
        !tick || tick->ordinal==~(t_u64)0 || a->orchard_aw.latest>=~(t_u64)0-1) return 0;
    const orchard_clock_sample *last=&prior->io[1].sample;
    if (last->token!=prior->sequence+1 || last->request || last->result || !last->tsf_us ||
        !orchard_clock_current(a->priv[0],last) || last->after_ns>=g->slot.start_ns) return 0;
    if (p->boundary.generation && (!inside_main || guard!=4 ||
        !orchard_boundary_current(&p->boundary,tick->generation,tick->ordinal,tick->policy,
                                  last->after_ns,g->slot.start_ns))) return 0;
    p->reference=*last;
    p->target=g;
    p->saved=*g;
    p->initial=*tick;
    p->inside_main=inside_main;
    p->latest=a->orchard_aw.latest;
    p->pair=q;
    p->token=token;
    p->ppm=ppm;
    p->guard=guard;
    __builtin_memcpy(p->country,a->country_code,2);
    return orchard_phase_mark(a,p,tick);
}

static inline int orchard_phase_begin(mlan_adapter *a,orchard_local_phase *p,
                                      const orchard_aw_grant *g,const orchard_clock_pair *prior,
                                      orchard_clock_pair *q,t_ptr token,t_u32 guard,t_u32 ppm,
                                      const orchard_local_tick *tick)
{
    return orchard_phase_begin_on(a,p,g,prior,q,token,guard,ppm,tick,MFALSE);
}
