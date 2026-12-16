// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerTimeline.h"

/* The PCIe owner has unmapped the complete ring buffer but has not yet
 * published it to the receive queue. This is a host observation, NOT the
 * over-the-air arrival time. Never derive a peer clock from this sample.
 * The same owner serializes timeline replacement and queue handling. */
static inline void orchard_rx_mark(mlan_adapter *a, mlan_buffer *p)
{
    p->orchard_rx_revision=0;
    p->orchard_rx_seen=0;
    const RxPD *pd=orchard_ring_descriptor(a,p);
    if (!pd || a->card_type!=CARD_TYPE_PCIE8897 ||
        pd->bss_type!=MLAN_BSS_TYPE_WIFIDIRECT || pd->bss_num || pd->rx_pkt_type) return;

    const orchard_aw_state *state=&a->orchard_aw;
    const t_u64 revision=state->local.revision;
    t_u64 ns=0;
    if (!revision || revision!=state->latest || !orchard_aw_settled(state) ||
        !orchard_same_association(a,p->orchard_association) ||
        !orchard_clock_now(a,&ns) || !ns || revision!=state->local.revision ||
        ns<state->local.open_ns || ns>=state->local.close_ns ||
        ns<state->remote.slot.start_ns || ns>=state->remote.slot.end_ns) return;
    p->orchard_rx_seen=ns;
    p->orchard_rx_revision=revision;
}

/* Recheck the host-side interval at the delivery boundary. A revision
 * belongs to one policy, one AP association and one peer. No new grant
 * (even for the same addresses) can adopt a queued packet. */
static inline int orchard_rx_window(mlan_adapter *a, const mlan_buffer *p,
                                     const orchard_peer_binding *link, t_u64 previous,
                                     t_u64 *observed)
{
    if (!a || !p || !link || !p->orchard_rx_seen || p->bss_index!=1 ||
        p->orchard_association!=link->association ||
        !orchard_current(a,a->priv[1],p->orchard_rx)) return 0;
    const t_u64 revision=p->orchard_rx_revision;
    orchard_home_slot slot;
    t_u64 now;
    if (!orchard_aw_slot(a,revision,link,&slot) ||
        p->orchard_rx_seen<slot.start_ns || p->orchard_rx_seen>=slot.end_ns ||
        !orchard_home_current(a,link,&slot,previous>p->orchard_rx_seen ? previous : p->orchard_rx_seen,&now) ||
        revision!=a->orchard_aw.local.revision || revision!=a->orchard_aw.latest ||
        !orchard_neighbor(a,link) || !orchard_aw_settled(&a->orchard_aw)) return 0;
    if (observed) *observed=now;
    return 1;
}

/* Caller supplies disjoint, private storage. Only the returned byte count
 * authorizes consumption, never a pointer into a completed MLAN buffer. */
static inline unsigned orchard_rx_copy_at(mlan_adapter *a,const mlan_buffer *p,t_u32 capacity,
                                        const orchard_peer_binding *link,t_u8 *dst,unsigned space,
                                        t_u64 *observed)
{
    orchard_peer_ipv6 view;
    t_u64 before;
    if (!dst || !observed || !orchard_rx_window(a,p,link,*observed,&before) ||
        !orchard_peer_receive(a,p,capacity,link,&view) || space<14u+view.bytes) return 0;
    const unsigned bytes=14u+view.bytes;
    __builtin_memcpy(dst,view.ethernet,14);
    __builtin_memcpy(dst+14,view.ipv6,view.bytes);
    if (!orchard_rx_window(a,p,link,before,observed)) {
        __builtin_memset(dst,0,bytes);
        return 0;
    }
    return bytes;
}

static inline unsigned orchard_rx_copy(mlan_adapter *a,const mlan_buffer *p,t_u32 capacity,
                                        const orchard_peer_binding *link,t_u8 *dst,unsigned space)
{
    t_u64 observed=0;
    return orchard_rx_copy_at(a,p,capacity,link,dst,space,&observed);
}
