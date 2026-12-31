// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerFollow.h"
#include "PeerSchedule.h"

// A direct station can announce less often than once per AW. Advance only
// by whole periods of the first, frozen host epoch. Never take the skipped
// period count or a timing correction from the second advertisement.
static inline int orchard_follow_confirm(orchard_follower *f,const orchard_aw_timing *first,
        const orchard_aw_timing *next,const orchard_peer_binding *peer,t_u64 now,t_u64 due)
{
    const t_u64 period=16384000;
    if (!f->start_ns || f->locked || f->ordinal!=(t_u64)first->counter+1 ||
        now<f->start_ns || now-f->start_ns>=4*period || due<=now || due-now>=period) return 0;
    const t_u64 steps=(now-f->start_ns)/period;
    const t_u64 ordinal=f->ordinal+steps;
    if ((t_u16)ordinal!=next->counter) return 0;
    const int same=first->counter/4==next->counter/4;
    if (same) {
        if (!orchard_aw_same_visit(first,next,peer)) return 0;
    } else if (!orchard_aw_continuous(first,next,peer) ||
               (first->counter/4+1u)%16384!=next->counter/4) return 0;
    const t_u64 current=f->start_ns+steps*period;
    if (current>~(t_u64)0-2*period) return 0;
    const t_u64 target=current+period;
    if ((target>due ? target-due : due-target)>1024000) return 0;
    f->ordinal=ordinal;
    f->start_ns=current;
    f->locked=1;
    return 1;
}
