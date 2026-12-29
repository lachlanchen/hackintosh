// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#if !defined(ORCHARD_PEER_WAKE) || !defined(ORCHARD_PEER_LATE)
#error "A connected-event receipt requires the attended station worker"
#endif

/* MLAN alone writes association numbers. A disconnect or RF notification
 * may increment that counter before the first successful join. The only
 * issuer here is the fresh association response, never a channel update.
 * Retain no BSS descriptor, address, SSID or borrowed MLAN pointer. */
static inline void orchard_join_begin(mlan_adapter *a,t_u64 current,unsigned primary)
{
    const t_u64 previous=__atomic_load_n(&a->orchard_first.receipt_join,__ATOMIC_ACQUIRE);
    const t_u64 down=__atomic_load_n(&a->orchard_first.receipt_down,__ATOMIC_ACQUIRE);
    __atomic_store_n(&a->orchard_first.receipt_token,0,__ATOMIC_RELEASE);
    if (previous && !(previous<down && down<current)) {
        // A second response without a witnessed link-down cannot replace
        // even an unclaimed, unsupported or failed first association.
        __atomic_store_n(&a->orchard_first.receipt_join,~(t_u64)0,__ATOMIC_RELEASE);
        return;
    }
    __atomic_store_n(&a->orchard_first.receipt_primary,primary,__ATOMIC_RELEASE);
    __atomic_store_n(&a->orchard_first.receipt_join,current,__ATOMIC_RELEASE);
}

static inline void orchard_join_down(mlan_adapter *a,t_u64 current)
{
    const t_u64 prior=__atomic_load_n(&a->orchard_first.receipt_join,__ATOMIC_ACQUIRE);
    if (prior && prior<current) {
        __atomic_store_n(&a->orchard_first.receipt_token,0,__ATOMIC_RELEASE);
        __atomic_store_n(&a->orchard_first.receipt_down,current,__ATOMIC_RELEASE);
    }
}

static inline unsigned orchard_join_reason(const mlan_adapter *a,t_u64 start,t_u64 current,t_ptr token)
{
    const t_ptr event=__atomic_load_n(&a->orchard_first.receipt_token,__ATOMIC_ACQUIRE);
    const t_u64 join=__atomic_load_n(&a->orchard_first.receipt_join,__ATOMIC_ACQUIRE);
    if (!join || join==~(t_u64)0) return 15;
    if (current!=join || current<=start ||
        __atomic_load_n(&a->orchard_first.receipt_down,__ATOMIC_ACQUIRE)>=join) return 16;
    const unsigned primary=__atomic_load_n(&a->orchard_first.receipt_primary,__ATOMIC_ACQUIRE);
    if (!orchard_home_primary(primary)) return 17;
    if (!event || event!=token) return 18;
    return orchard_same_association(a,current) &&
        __atomic_load_n(&a->orchard_first.receipt_token,__ATOMIC_ACQUIRE)==event ? 0u : 19u;
}
