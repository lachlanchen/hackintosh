// SPDX-License-Identifier: GPL-2.0-only
#pragma once

/* Test-only, after mlan_main.h. MLAN serializes init/free. Store each slot's
 * generation on the adapter, not in the memory reused for mlan_private.
 * An odd generation is live. Zero, even and exhausted slots cannot send. */
static inline t_u64 orchard_epoch(const mlan_adapter *a, unsigned slot)
{
    return __atomic_load_n(&a->orchard_epoch[slot], __ATOMIC_ACQUIRE);
}

static inline void orchard_stamp(const mlan_adapter *a, t_u64 stamp[2])
{
    stamp[0] = orchard_epoch(a, 0);
    stamp[1] = orchard_epoch(a, 1);
}

static inline int orchard_port(const mlan_adapter *a, const mlan_private *p, unsigned i)
{
    return i < 2 && a && a->priv_num <= 2 && i < a->priv_num &&
           p && p->adapter == a && a->priv[i] == p && p->bss_index == i &&
           p->bss_role == MLAN_BSS_ROLE_STA && !p->bss_num && !p->bss_virtual &&
           p->bss_type == (i ? MLAN_BSS_TYPE_WIFIDIRECT : MLAN_BSS_TYPE_STA) &&
           p->frame_type == MLAN_DATA_FRAME_TYPE_ETH_II;
}

static inline int orchard_current(const mlan_adapter *a, const mlan_private *p,
                                  const t_u64 stamp[2])
{
    if (!p || !orchard_port(a, p, p->bss_index) ||
        !(stamp[0] & 1) || stamp[0] != orchard_epoch(a, 0))
        return 0;
    return !p->bss_index || (orchard_port(a, a->priv[0], 0) &&
           (stamp[1] & 1) && stamp[1] == orchard_epoch(a, 1));
}

/* A reassociation can keep the same port, MAC, channel and AP address.
 * Advance a separate stamp so pending radio cleanup still owns its port.
 * MLAN serializes association and channel events. Saturate, never wrap. */
static inline t_u64 orchard_association(const mlan_adapter *a)
{
    return __atomic_load_n(&a->orchard_association, __ATOMIC_ACQUIRE);
}

static inline int orchard_same_association(const mlan_adapter *a, t_u64 stamp)
{
    return stamp && stamp != ~(t_u64)0 && stamp == orchard_association(a);
}

static inline void orchard_association_changed(const mlan_private *sta)
{
    mlan_adapter *a = sta ? sta->adapter : MNULL;
    if (!orchard_port(a, sta, 0))
        return;
    orchard_aw_revoke(&a->orchard_aw);
    t_u64 before = orchard_association(a);
    if (before != ~(t_u64)0)
        __atomic_store_n(&a->orchard_association, before + 1, __ATOMIC_RELEASE);
}

/* Permit address discovery during initialization. Do not pass peer traffic
 * while firmware still reports the station's address for both ports. */
static inline int orchard_data_current(const mlan_adapter *a, const mlan_private *p,
                                       const t_u64 stamp[2])
{
    if (!orchard_current(a, p, stamp))
        return 0;
    if (!p->bss_index)
        return 1;
    const t_u8 *sta = a->priv[0]->curr_addr, *peer = p->curr_addr;
    t_u8 primary = 0, second = 0, distinct = 0;
    for (unsigned i = 0; i < MLAN_MAC_ADDR_LENGTH; ++i) {
        primary |= sta[i];
        second |= peer[i];
        distinct |= sta[i] ^ peer[i];
    }
    return !((sta[0] | peer[0]) & 1) && primary && second && distinct;
}

static inline void orchard_retire(mlan_private *p)
{
    mlan_adapter *a = p->adapter;
    if (p->bss_index > 1 || a->priv[p->bss_index] != p)
        return;
    orchard_aw_revoke(&a->orchard_aw);
    /* Retiring the station also invalidates its peer, never the reverse. */
    for (unsigned i = p->bss_index; i < 2; ++i) {
        const t_u64 live = orchard_epoch(a, i);
        if (live & 1)
            __atomic_store_n(&a->orchard_epoch[i], live + 1, __ATOMIC_RELEASE);
    }
}

static inline int orchard_publish(mlan_private *p)
{
    mlan_adapter *a = p->adapter;
    const unsigned i = p->bss_index;
    if (!orchard_port(a, p, i) ||
        (i && !(orchard_epoch(a, 0) & 1)))
        return 0;
    const t_u64 closed = orchard_epoch(a, i);
    if ((closed & 1) || closed == (t_u64)-2)
        return 0;
    __atomic_store_n(&a->orchard_epoch[i], closed + 1, __ATOMIC_RELEASE);
    return 1;
}
