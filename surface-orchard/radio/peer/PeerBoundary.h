// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerOpportunity.h"

/* The synchronized scheduler can roll over before the remote guard
 * opens. Record the transition, not just the last observed ordinal.
 * Only the MLAN worker writes this record while it owns the prediction. */
typedef struct {
    t_u64 generation,ordinal,policy,lower_ns,upper_ns,last_ns;
} orchard_boundary;

static inline int orchard_boundary_read(orchard_boundary *b,t_u64 generation,
                                        t_u64 ordinal,t_u64 policy,t_u64 before,t_u64 after)
{
    if (!b || !generation || !before || before>after || after-before>1000000 ||
        policy>=~(t_u64)0-6 || before<b->last_ns || ordinal==~(t_u64)0) return 0;
    if (!b->generation) {
        b->generation=generation;
        b->ordinal=ordinal;
        b->policy=policy;
        b->lower_ns=before;
    } else if (generation!=b->generation || policy!=b->policy) {
        return 0;
    } else if (!b->upper_ns && ordinal==b->ordinal) {
        b->lower_ns=before;
    } else {
        if (ordinal!=b->ordinal+1) return 0;
        // Include both calls' uncertainty, even if each read is fast.
        if (!b->upper_ns) {
            if (after<=b->lower_ns || after-b->lower_ns>1000000) return 0;
            b->upper_ns=after;
        }
    }
    b->last_ns=after;
    return 1;
}

/* A pre-control observation is only clock evidence. Require exactly
 * the six committed fields, no replacements, and the same running
 * clock on the far side of the edge. No supplied time is a grant. */
static inline int orchard_boundary_current(const orchard_boundary *b,
                          t_u64 generation,t_u64 ordinal,t_u64 policy,
                          t_u64 calibrated,t_u64 opening)
{
    return b && generation && b->generation==generation && b->ordinal<~(t_u64)0-1 &&
        ordinal==b->ordinal+1 && b->policy<~(t_u64)0-6 && policy==b->policy+6 &&
        calibrated && calibrated<b->lower_ns && b->lower_ns<b->upper_ns &&
        b->upper_ns-b->lower_ns<=1000000 && b->upper_ns<=b->last_ns &&
        b->last_ns<opening;
}

/* Intersect the fresh station projection with a 16 TU local window on
 * the continuous clock. Four TU at each end plus outward-rounded drift.
 * Round against the whole period, never against just the elapsed part. */
static inline int orchard_boundary_clip(const orchard_boundary *b,t_u32 ppm,
                                         orchard_home_slot *slot)
{
    const t_u64 period=16384000;
    if (!slot || !slot->worst_ns || !slot->start_ns || !b || !b->lower_ns ||
        b->upper_ns<=b->lower_ns || b->upper_ns-b->lower_ns>1000000 ||
        b->lower_ns>~(t_u64)0-period || !ppm || ppm>1000) return 0;
    const t_u64 margin=4096000+(period*ppm+999999)/1000000;
    const t_u64 open=b->upper_ns+margin, close=b->lower_ns+period-margin;
    const t_u64 lo=open>slot->start_ns ? open : slot->start_ns;
    const t_u64 hi=close<slot->end_ns ? close : slot->end_ns;
    if (lo>=hi || hi-lo<slot->worst_ns) return 0;
    slot->start_ns=lo;
    slot->end_ns=hi;
    return 1;
}
