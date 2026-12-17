// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerArrival.h"
#include "PeerCalibration.h"

/* Inverse of the station projection. One us tick occupies 1000 ns
 * +/- ppm/1000. Inputs are bounded to 131072000 ns before scaling. */
static inline t_u64 orchard_cross_floor(t_u64 ns,t_u32 ppm)
{
    return ns*1000/(1000000u+ppm);
}
static inline t_u64 orchard_cross_ceil(t_u64 ns,t_u32 ppm)
{
    const t_u32 divider=1000000u-ppm;
    return (ns*1000+divider-1)/divider;
}

/* Enclose a continuous-time observation in station microseconds. This is
 * common to device latches and the independently watched local scheduler.
 * A host timestamp alone cannot establish either endpoint of this pair. */
static inline int orchard_cross_interval(const orchard_clock_sample *a,const orchard_clock_sample *b,
        t_u64 first,t_u64 last,t_u32 ppm,t_u64 *lower,t_u64 *upper)
{
    if (!a || !b || !lower || !upper || lower==upper || !ppm || ppm>1000 ||
        !a->before_ns || a->before_ns>=a->after_ns || a->after_ns>=first || first>=last ||
        last>=b->before_ns || b->before_ns>=b->after_ns || b->after_ns-a->before_ns>131072000 ||
        a->after_ns-a->before_ns>1000000 || b->after_ns-b->before_ns>1000000 ||
        !a->tsf_us || b->tsf_us<=a->tsf_us || b->tsf_us>~(t_u64)0-524288) return 0;
    const t_u64 dt=b->tsf_us-a->tsf_us;
    if (dt+1<orchard_cross_floor(b->before_ns-a->after_ns,ppm) ||
        dt>1+orchard_cross_ceil(b->after_ns-a->before_ns,ppm)) return 0;
    const t_u64 da=orchard_cross_floor(first-a->after_ns,ppm);
    const t_u64 db=orchard_cross_ceil(last-a->before_ns,ppm);
    const t_u64 dc=orchard_cross_ceil(b->after_ns-first,ppm);
    const t_u64 dd=orchard_cross_floor(b->before_ns-last,ppm);
    if (b->tsf_us<=dc) return 0;
    const t_u64 lo1=a->tsf_us+da,hi1=a->tsf_us+1+db;
    const t_u64 lo2=b->tsf_us-dc,hi2=b->tsf_us+1-dd;
    if (lo1>hi2 || lo2>hi1) return 0;
    /* Both samples are quantized. Never narrow to their intersection. */
    const t_u64 lo=lo1<lo2 ? lo1 : lo2,hi=hi1>hi2 ? hi1 : hi2;
    if (hi<lo || hi-lo>1000) return 0;
    *lower=lo;
    *upper=hi;
    return 1;
}

static inline int orchard_cross_edge(orchard_rx_latch *out,int right,
                    const orchard_cross_event *e,const orchard_clock_sample *a,
                    const orchard_clock_sample *b,t_u32 ppm)
{
    const t_u64 period=e->stamp.period_ns,early=e->stamp.early_ns,late=e->stamp.late_ns;
    const t_u64 ns=(t_u64)1<<32;
    if (!early || late<=early || late-early>1000000 || e->era_ns>~(t_u64)0-late ||
        (period ? ((period!=ns && period!=ns*1000) || early>period || e->era_ns%period)
                : e->era_ns!=0)) return 0;
    t_u64 lo,hi;
    if (!orchard_cross_interval(a,b,e->before_ns,e->after_ns,ppm,&lo,&hi)) return 0;
    /* Use the inside device edge on each side. Account for the entire
     * device uncertainty in station time, including across counter zero. */
    const t_u64 pad=orchard_rx_upper(late-early,ppm);
    if (right) {
        if (lo<=pad) return 0;
        lo-=pad;
    } else hi+=pad;
    if (hi<lo || hi-lo>1000) return 0;
    *out=(orchard_rx_latch){e->binding,e->era_ns+(right ? early : late),
                            lo,hi,period,e->generation};
    return 1;
}

/* The MLAN worker owns all four observations. They are separate from the
 * final station clock pair used to schedule a future transmission. */
static inline int orchard_cross_pair(const mlan_adapter *card,const orchard_peer_binding *link,
                  const orchard_clock_sample *a,const orchard_clock_sample *b,
                  const orchard_cross_event *x,const orchard_cross_event *y,t_u32 ppm,
                  orchard_rx_latch *left,orchard_rx_latch *right)
{
    if (!card || !link || !a || !b || !x || !y || !left || !right || left==right ||
        !ppm || ppm>1000 || card->card_type!=CARD_TYPE_PCIE8897 || card->enable_net_mon ||
        !orchard_neighbor(card,link) ||
        !orchard_clock_current(card->priv[0],a) || !orchard_clock_current(card->priv[0],b) ||
        a->channel!=link->channel || !a->token || !b->token || a->token==b->token ||
        a->request || b->request || a->result || b->result || !a->tsf_us || b->tsf_us<=a->tsf_us ||
        b->tsf_us>~(t_u64)0-524288 || !a->before_ns || a->before_ns>=a->after_ns ||
        a->after_ns>=b->before_ns || b->before_ns>=b->after_ns ||
        b->after_ns-a->before_ns>131072000 || a->after_ns-a->before_ns>1000000 ||
        b->after_ns-b->before_ns>1000000 || !x->serial || y->serial<=x->serial ||
        !x->generation || x->generation!=y->generation || x->after_ns>=y->before_ns ||
        x->stamp.period_ns!=y->stamp.period_ns || !orchard_aw_same_peer(&x->binding,link) ||
        !orchard_aw_same_peer(&y->binding,link)) return 0;
    orchard_rx_latch l,r;
    if (!orchard_cross_edge(&l,0,x,a,b,ppm) || !orchard_cross_edge(&r,1,y,a,b,ppm) ||
        l.device_ns>=r.device_ns || l.last_us>=r.first_us) return 0;
    const t_u64 span=r.device_ns-l.device_ns;
    if (span>131072000 || orchard_rx_lower(span,ppm)>r.last_us-l.first_us ||
        orchard_rx_upper(span,ppm)<r.first_us-l.last_us) return 0;
    *left=l;
    *right=r;
    return 1;
}

/* Only the serialized worker may consume a pair. Consume a ready pair
 * before reviewing the events, even if the measurement is unusable.
 * An outstanding command still owns its buffers and must drain normally. */
static inline int orchard_cross_consume(mlan_adapter *card,const orchard_peer_binding *link,
                  orchard_clock_pair *pair,const orchard_cross_event *x,
                  const orchard_cross_event *y,t_u32 ppm,
                  orchard_rx_latch *left,orchard_rx_latch *right,t_u32 inside_main)
{
    if (!card || !pair || pair->adapter!=card || pair->issued!=2 ||
        orchard_pair_review(pair,card->priv[0],pair->sequence,inside_main)!=ORCHARD_PAIR_READY) return 0;
    pair->consumed=1;
    const orchard_clock_sample *a=&pair->io[0].sample,*b=&pair->io[1].sample;
    return pair->sequence && pair->sequence!=(t_ptr)-1 &&
           pair->sequence==a->token && pair->sequence+1==b->token &&
           orchard_cross_pair(card,link,a,b,x,y,ppm,left,right);
}
