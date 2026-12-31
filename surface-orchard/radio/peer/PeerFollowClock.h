// SPDX-License-Identifier: GPL-2.0-only
#pragma once

// Relate one radio-local timestamp to the continuous host clock, using
// the firmware query on either side of that receipt. Neither firmware
// query nor the descriptor is an AP, host dequeue or sender timestamp.
static inline int orchard_follow_edge(const orchard_peer_latch *x,const orchard_peer_latch *y,
        orchard_rx_stamp rx,const orchard_aw_timing *t,t_u32 ppm,t_u64 *edge)
{
    if (!rx.early_ns || rx.late_ns<rx.early_ns || rx.late_ns-rx.early_ns>1000000 ||
        rx.period_ns || !orchard_aw_interior(t) || !t->remaining || t->remaining>64 ||
        !ppm || ppm>1000 || !x->us || x->us>=y->us || y->us>~(t_u64)0/1000 ||
        (x->us+1)*1000>rx.early_ns || y->us*1000<rx.late_ns ||
        x->after_ns>=y->before_ns ||
        __atomic_load_n(&x->state,__ATOMIC_ACQUIRE)!=OrchardLatchDone ||
        __atomic_load_n(&y->state,__ATOMIC_ACQUIRE)!=OrchardLatchDone) return 0;
    const t_u64 mid=rx.early_ns+(rx.late_ns-rx.early_ns)/2;
    const t_u64 due=mid/1000+(1+(t->remaining-1)%16)*1024;
    const orchard_clock_sample left={.tsf_us=x->us,.before_ns=x->before_ns,.after_ns=x->after_ns};
    const orchard_clock_sample right={.tsf_us=y->us,.before_ns=y->before_ns,.after_ns=y->after_ns};
    t_u64 first,last;
    if (!orchard_clock_boundary(&left,&right,due,ppm,0,&first) ||
        !orchard_clock_boundary(&left,&right,due,ppm,1,&last) ||
        last<first || last-first>1000000 || first<=y->after_ns) return 0;
    *edge=first+(last-first)/2;
    return 1;
}

#ifdef ORCHARD_PEER_EMBEDDED
#include "PeerFollowGap.h"
#endif

// Discipline once from a directly elected master. The hardware stamps
// must already have passed the independent station tests. Freeze the
// first phase before a second frame can arrive. That frame may reject
// the oscillator, never tune it or supply its live window count.
static __attribute__((noinline)) void orchard_follow_sample(orchard_prediction *s,orchard_rx_stamp rx)
{
    orchard_follower *f=&s->follow;
    const unsigned n=s->count;
    const orchard_aw_timing *t=&s->samples[n].timing;
    t_u64 due=0;
    if (!s->measure || !s->bracketed || !orchard_aw_direct_source(t,&s->peer) ||
        !orchard_follow_edge(&s->edges[2*n],&s->edges[2*n+1],rx,t,s->ppm,&due) ||
        due<=s->last_ns || due-s->last_ns>=16384000 || due>~(t_u64)0-32768000) return;
    if (!n) {
        // Establish the network epoch of the NEXT edge; the local clock
        // thereafter advances solely in 16 TU periods on continuous time.
        if (f->start_ns) return;
        f->start_ns=due;
        f->ordinal=(t_u64)t->counter+1;
        return;
    }
#ifdef ORCHARD_PEER_EMBEDDED
    if (s->clock_generation)
        (void)orchard_follow_confirm(f,&s->samples[0].timing,t,&s->peer,s->last_ns,due);
#else
    if (!f->start_ns || f->start_ns>s->last_ns || !s->clock_generation ||
        (t_u16)f->ordinal!=t->counter || !orchard_aw_same_visit(&s->samples[0].timing,t,&s->peer))
        return;
    const t_u64 target=f->start_ns+16384000;
    if (s->last_ns>=target || (target>due ? target-due : due-target)>1024000) return;
    f->locked=1;
#endif
}
