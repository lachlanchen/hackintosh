// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#if !defined(ORCHARD_DEFER_HOME) || !defined(ORCHARD_PEER_STATION) || !defined(ORCHARD_PEER_TURNS)
#error "First-home deferral requires the isolated private station worker"
#endif
#include "PeerHome.h"
#ifdef ORCHARD_PEER_JOIN
#include "PeerJoin.h"
#endif

/* One immutable trail, never a rearm. Only MLAN reads private station
 * fields. The host publishes its generation from under the connect lock.
 * A channel change advances the association counter but supplies none of
 * these marks. No previous peer command may have owned the slot. */
static inline t_u64 orchard_home_event(mlan_private *sta)
{
    mlan_adapter *a=sta ? sta->adapter : MNULL;
    if (!orchard_port(a,sta,0) || !sta->media_connected ||
        __atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE)) return 0;
    const t_u64 tag=orchard_association(a);
    return tag==~(t_u64)0 ? 0 : tag;
}

static inline void orchard_home_joined(mlan_private *sta)
{
    const t_u64 current=orchard_home_event(sta);
    if (!current) return;
    mlan_adapter *a=sta->adapter;
    const unsigned channel=sta->curr_bss_params.bss_descriptor.channel;
#ifdef ORCHARD_PEER_JOIN
    orchard_join_begin(a,current,channel);
#endif
    if (!channel || channel>165) return;
    if (!orchard_home_primary(channel)) {
        t_u64 empty=0;
        (void)__atomic_compare_exchange_n(&a->orchard_first.outside,&empty,current,0,
                                          __ATOMIC_RELEASE,__ATOMIC_RELAXED);
        return;
    }
    const t_u64 down=__atomic_load_n(&a->orchard_first.down,__ATOMIC_ACQUIRE);
#ifdef ORCHARD_PEER_LATE
    // A supported *first* join can also disappear before the desktop
    // request. A roam or a later association must never replace this mark.
    if (!down && !__atomic_load_n(&a->orchard_first.outside,__ATOMIC_ACQUIRE)) {
        t_u64 empty=0;
        (void)__atomic_compare_exchange_n(&a->orchard_first.parked,&empty,current,0,
                                          __ATOMIC_RELEASE,__ATOMIC_RELAXED);
    }
#endif
    if (down && down+1==current)
        __atomic_store_n(&a->orchard_first.ready,current,__ATOMIC_RELEASE);
}

static inline t_u64 orchard_home_initial(const mlan_adapter *a)
{
    const t_u64 outside=__atomic_load_n(&a->orchard_first.outside,__ATOMIC_ACQUIRE);
#ifdef ORCHARD_PEER_LATE
    const t_u64 parked=__atomic_load_n(&a->orchard_first.parked,__ATOMIC_ACQUIRE);
    if (parked) return outside ? 0 : parked;
#endif
    return outside;
}

static inline void orchard_home_down(mlan_private *sta)
{
    const t_u64 current=orchard_home_event(sta);
    if (!current) return;
    mlan_adapter *a=sta->adapter;
    const t_u64 first=orchard_home_initial(a);
#ifdef ORCHARD_PEER_JOIN
    orchard_join_down(a,current);
#endif
    if (first && first+1==current && __atomic_load_n(&a->orchard_first.publication,__ATOMIC_ACQUIRE))
        __atomic_store_n(&a->orchard_first.down,current,__ATOMIC_RELEASE);
}

/* Defer without touching the probe, its mailbox or the adapter's slot.
 * Never use the first publication as the new connection's authority. */
static inline int orchard_home_defer(mlan_adapter *a,t_ptr token)
{
    const t_u64 first=__atomic_load_n(&a->orchard_first.outside,__ATOMIC_ACQUIRE);
    if (!orchard_same_association(a,first)) return 0;
    t_ptr empty=0;
    (void)__atomic_compare_exchange_n(&a->orchard_first.publication,&empty,token,0,
                                      __ATOMIC_RELEASE,__ATOMIC_RELAXED);
    return 1;
}

static inline int orchard_home_resumed(const mlan_adapter *a,t_u64 start,t_u64 current,t_ptr token)
{
    if (start>=~(t_u64)0-3 || current!=start+3 ||
        __atomic_load_n(&a->orchard_first.ready,__ATOMIC_ACQUIRE)!=current ||
        __atomic_load_n(&a->orchard_first.down,__ATOMIC_ACQUIRE)!=start+2 ||
        orchard_home_initial(a)!=start+1) return 0;
    const t_ptr old=__atomic_load_n(&a->orchard_first.publication,__ATOMIC_ACQUIRE);
    return old && old<=0xffffffffU-2 && token==old+2 && orchard_same_association(a,current);
}
