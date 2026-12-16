// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerSampler.h"

/* Offline, serialized by the MLAN owner. One nonmoving allocation for the
 * whole pair. A late/cancelled IOCTL still owns its request until completion
 * AND transport cleanup. Never release storage on a host timeout alone. */
enum orchard_pair_state {
    ORCHARD_PAIR_WAIT,       /* Retain storage; never block the worker. */
    ORCHARD_PAIR_SUBMITTED,  /* Owner must dispatch the normal main loop. */
    ORCHARD_PAIR_READY,      /* Drained; one window projection is possible. */
    ORCHARD_PAIR_RETIRED,    /* Drained, or no request accepted. */
    ORCHARD_PAIR_DUE         /* Internal: the owner may prepare one GET. */
};

static inline void orchard_pair_discard(orchard_clock_pair *pair)
{
    if (pair) pair->discard = 1;
}

/* Called from the station completion callback, possibly under the command
 * lock. Do not inspect queues, free memory or chain a new command here. */
static inline int orchard_pair_completed(orchard_clock_pair *pair, const mlan_private *sta,
                                         const mlan_ioctl_req *r, mlan_status status)
{
    if (!pair || !pair->issued || pair->issued > 2 || !sta || pair->adapter != sta->adapter)
        return 0;
    orchard_clock_io *io = &pair->io[pair->issued-1];
    if (!orchard_clock_completed(sta, io, r, status))
        return 0;
    if (!io->sample.tsf_us)
        pair->discard = 1;
    return 1;
}

/* Never issue from a callback. The caller invalidates
 * the pair before suspend, reset, scan or owner teardown. Token pairs must
 * be unique for the life of the station. No peer address or channel changes. */
static inline enum orchard_pair_state orchard_pair_review(orchard_clock_pair *pair,
        const mlan_private *sta, t_ptr sequence, t_u32 inside_main)
{
    if (!pair || pair->issued > 2)
        return ORCHARD_PAIR_WAIT;
    if (!pair->issued) {
        if (!sequence || sequence == (t_ptr)-1 || pair->discard || pair->consumed ||
            !orchard_clock_connected(sta))
            return ORCHARD_PAIR_RETIRED;
        const t_u32 channel = sta->curr_bss_params.bss_descriptor.channel;
        if (channel != 6 && channel != 44 && channel != 149)
            return ORCHARD_PAIR_RETIRED;
        if (!orchard_commands_drained(sta->adapter,inside_main))
            return ORCHARD_PAIR_WAIT;
        pair->adapter = sta->adapter;
        pair->sequence = sequence;
    } else {
        if (!sta || sta->adapter != pair->adapter) {
            pair->discard = 1;
            return ORCHARD_PAIR_WAIT;
        }
        const orchard_clock_sample *s = &pair->io[pair->issued-1].sample;
        t_u64 now = 0;
        if (!pair->discard && (pair->sequence != sequence || !orchard_clock_current(sta, s) ||
            !orchard_clock_now(pair->adapter, &now) || now < s->before_ns ||
            (s->request && now - s->before_ns > 1000000) ||
            now < s->after_ns || now - pair->io[0].sample.before_ns > 65536000))
            pair->discard = 1;
        if (s->request || !orchard_commands_drained(pair->adapter,inside_main))
            return ORCHARD_PAIR_WAIT;
        if (pair->discard || pair->consumed || !s->tsf_us)
            return ORCHARD_PAIR_RETIRED;
        if (pair->issued == 2)
            return ORCHARD_PAIR_READY;
        if (now <= s->after_ns)
            return ORCHARD_PAIR_WAIT;
    }
    return ORCHARD_PAIR_DUE;
}

static inline enum orchard_pair_state orchard_pair_step(orchard_clock_pair *pair,
                                                       const mlan_private *sta, t_ptr sequence)
{
    enum orchard_pair_state next=orchard_pair_review(pair,sta,sequence,MFALSE);
    if (next!=ORCHARD_PAIR_DUE) return next;
    const unsigned index = pair->issued++;
    orchard_clock_io *io = &pair->io[index];
    if (!orchard_clock_issue(sta, io, sequence + index)) {
        pair->discard = 1;
        return io->sample.request || !orchard_clock_idle(pair->adapter) ?
            ORCHARD_PAIR_WAIT : ORCHARD_PAIR_RETIRED;
    }
    return io->sample.request ? ORCHARD_PAIR_SUBMITTED : ORCHARD_PAIR_WAIT;
}

/* A caller must supply independently verified station-TSF boundaries.
 * Consumption cannot start a command, synthesize a peer or retry a slot. */
static inline int orchard_pair_project_on(orchard_clock_pair *pair, const mlan_private *sta,
                                       t_u64 open_us, t_u64 close_us, t_u32 ppm, t_u64 worst_ns,
                                       orchard_home_slot *slot,t_u32 inside_main)
{
    if (!pair || pair->issued != 2 ||
        orchard_pair_review(pair,sta,pair->sequence,inside_main) != ORCHARD_PAIR_READY)
        return 0;
    pair->consumed = 1;
    return orchard_clock_slot(sta,&pair->io[0].sample,&pair->io[1].sample,
                              open_us,close_us,ppm,worst_ns,slot);
}

static inline int orchard_pair_project(orchard_clock_pair *pair,const mlan_private *sta,
        t_u64 open_us,t_u64 close_us,t_u32 ppm,t_u64 worst_ns,orchard_home_slot *slot)
{
    return orchard_pair_project_on(pair,sta,open_us,close_us,ppm,worst_ns,slot,MFALSE);
}
