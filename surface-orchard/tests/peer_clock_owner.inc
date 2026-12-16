// SPDX-License-Identifier: GPL-2.0-only
#include "StationClock.h"
static orchard_tsf_trial trial_owner;
static t_u32 owner_generation;

static t_void *clock_owner(t_void *ctx,t_u32 *generation)
{
    (void)ctx;
    const t_u32 phase=orchard_tsf_phase(&trial_owner);
    if (phase<ORCHARD_TSF_READY || phase>=ORCHARD_TSF_FAILED) return MNULL;
    *generation=owner_generation;
    return &trial_owner;
}

static t_bool clock_claims(t_void *ctx,const mlan_ioctl_req *r)
{
    (void)ctx;
    return r==&trial_owner.io[0].request || r==&trial_owner.io[1].request;
}

static void clock_callbacks(mlan_callbacks *cb)
{
    cb->orchard_clock_owner=clock_owner;
    cb->orchard_clock_claims=clock_claims;
}
