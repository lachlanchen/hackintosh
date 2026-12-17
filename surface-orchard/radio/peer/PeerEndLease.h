// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerObservation.h"

/* A single-purpose, one-way exchange. No MLAN pointers or copy of an
 * address grant. The worker publishes immutable timing requirements; the
 * controller can supply one independently current scheduler observation.
 * Both allocations are wired through callback drain, even after a stop. */
enum { OrchardEndIdle, OrchardEndOffered, OrchardEndWriting, OrchardEndReady, OrchardEndStopped };
enum { OrchardEndMarginNs=136000 };
typedef struct {
    orchard_stamp_count phase;
    orchard_stamp_word requested_ns,sampled_ns,ordinal;
    orchard_stamp_word posted_ns;
    orchard_local_schedule clock;
} orchard_end_lease;

static inline void orchard_end_cancel(orchard_end_lease *l)
{
    __atomic_store_n(&l->phase,OrchardEndStopped,__ATOMIC_RELEASE);
}

static inline int orchard_end_offer(orchard_end_lease *l,orchard_stamp_word requested,
                                    orchard_stamp_word sampled,orchard_stamp_word ordinal)
{
    if (__atomic_load_n(&l->phase,__ATOMIC_ACQUIRE)!=OrchardEndIdle ||
        !requested || sampled<requested || sampled-requested>=100000000 ||
        (ordinal&3) || ordinal>=~(orchard_stamp_word)0-4) return 0;
    l->requested_ns=requested;
    l->sampled_ns=sampled;
    l->ordinal=ordinal;
    orchard_stamp_count phase=OrchardEndIdle;
    return __atomic_compare_exchange_n(&l->phase,&phase,OrchardEndOffered,0,
                                       __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
}

/* Only the serialized controller may post. Require the two reads to
 * overlap on exactly the first measured edge, including the full epoch.
 * Neither expiry can be inferred from the other one. */
static inline int orchard_end_post(orchard_end_lease *l,const orchard_local_schedule *first,
                                    const orchard_local_schedule *next,orchard_stamp_word now)
{
    const orchard_stamp_word period=16384000;
    if (__atomic_load_n(&l->phase,__ATOMIC_ACQUIRE)!=OrchardEndOffered ||
        now<l->sampled_ns || now>=first->expires_ns || !first->probe ||
        first->probe>~(orchard_stamp_word)0-11 || next->probe!=first->probe+11 ||
        next->watch_group!=1 || first->watch_group!=1 || !next->generation ||
        next->generation!=first->generation || next->station!=first->station ||
        next->peer!=first->peer || !orchard_aw_same_peer(&next->binding,&first->binding) ||
        __builtin_memcmp(next->master,first->master,6) ||
        next->ordinal!=l->ordinal || next->ordinal<first->ordinal ||
        !first->edge_ns || next->edge_ns<first->edge_ns || next->edge_ns>l->requested_ns ||
        (next->edge_ns-first->edge_ns)%period ||
        (next->edge_ns-first->edge_ns)/period!=next->ordinal-first->ordinal ||
        now-next->edge_ns>=period || next->expires_ns<=now ||
        next->expires_ns-next->edge_ns<=4*period+1000000 ||
        next->expires_ns-l->requested_ns>100000000 ||
        next->ordinal>=~(orchard_stamp_word)0-(next->expires_ns-next->edge_ns-1)/period) return 0;
    orchard_stamp_count phase=OrchardEndOffered;
    if (!__atomic_compare_exchange_n(&l->phase,&phase,OrchardEndWriting,0,
                                      __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) return 0;
    l->clock=*next;
    l->posted_ns=now;
    phase=OrchardEndWriting;
    return __atomic_compare_exchange_n(&l->phase,&phase,OrchardEndReady,0,
                                        __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
}
