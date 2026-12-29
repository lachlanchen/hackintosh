// SPDX-License-Identifier: GPL-2.0-only
#ifndef ORCHARD_PEER_PACKET_H
#define ORCHARD_PEER_PACKET_H

#include "PeerOpportunity.h"

/* Experimental MOAL-owned Ethernet packet. Keep the original owner outside
 * MLAN's mutable buffer. The transport may prepend its descriptor in place. */
typedef struct {
    mlan_buffer packet;
    t_void *owner;
    const t_void *binding;
    t_u64 epoch[2];
    t_u8 *base;
    t_u32 offset, length, port;
    orchard_peer_binding peer;
    orchard_home_slot home;
    t_u64 admitted_ns, revision;
    t_u16 sequence;
#ifdef ORCHARD_HOST_MAILBOX
    t_ptr origin;
    t_u64 policy,handed_ns,until_ns;
#ifdef ORCHARD_TX_RECEIPT
    t_u64 pair_id;
#endif
#endif
} orchard_tx_packet;

static inline t_bool orchard_tx_init(orchard_tx_packet *tx, t_void *owner, t_u32 port,
                                     t_u8 *base, t_u32 capacity, t_u32 length)
{
    if (!tx || !owner || port > 1 || !base || length < 14 || length > 1514 ||
        capacity < MLAN_MIN_DATA_HEADER_LEN + length ||
        (t_ptr)base % DMA_ALIGNMENT || tx->owner || tx->packet.pdesc)
        return MFALSE;
    tx->owner = owner;
#ifdef ORCHARD_TX_RECEIPT
    tx->pair_id=0;
#endif
    tx->port = tx->packet.bss_index = port;
    tx->base = tx->packet.pbuf = base;
    tx->offset = tx->packet.data_offset = MLAN_MIN_DATA_HEADER_LEN;
    tx->length = tx->packet.data_len = length;
    tx->packet.buf_type = MLAN_BUF_TYPE_DATA;
    tx->packet.pdesc = tx;
    return MTRUE;
}

static inline orchard_tx_packet *orchard_tx_owned(t_void *owner, pmlan_buffer p)
{
    if (!owner || !p || p->pdesc != p)
        return 0;
    orchard_tx_packet *tx = (orchard_tx_packet *)p->pdesc;
    return tx->owner == owner ? tx : 0;
}

/* A late completion still belongs to its initial allocation. Never dereference
 * the saved interface here: the adapter may have torn it down already. */
static inline mlan_status orchard_tx_finish(t_void *owner, pmlan_buffer p,
                                            mlan_status result, t_u32 *port)
{
    orchard_tx_packet *tx = orchard_tx_owned(owner, p);
    if (!tx || !port)
        return MLAN_STATUS_FAILURE;
    *port = tx->port;
    p->pdesc = 0;
    tx->owner = 0;
    tx->binding = 0;
    tx->revision = 0;
#ifdef ORCHARD_HOST_MAILBOX
    tx->origin = 0;
    tx->policy = tx->handed_ns = tx->until_ns = 0;
#ifdef ORCHARD_TX_RECEIPT
    tx->pair_id=0;
#endif
#endif
    return p->bss_index == *port && *port <= 1 && result == MLAN_STATUS_SUCCESS
        ? MLAN_STATUS_SUCCESS : MLAN_STATUS_FAILURE;
}
#endif
