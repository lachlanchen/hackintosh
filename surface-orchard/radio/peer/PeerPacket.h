// SPDX-License-Identifier: GPL-2.0-only
#ifndef ORCHARD_PEER_PACKET_H
#define ORCHARD_PEER_PACKET_H

typedef struct {
    t_u64 epoch[2], association;
    t_u8 local[6], remote[6], channel;
} orchard_peer_binding;

/* A synchronized owner must supply this budget. It is not inferred from
 * beacon timing or from a successful remain-on-channel command. */
typedef struct {
    t_u64 start_ns, end_ns, worst_ns, association;
    t_u8 bssid[6], channel;
} orchard_home_slot;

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
    t_u64 admitted_ns;
    t_u16 sequence;
} orchard_tx_packet;

static inline t_bool orchard_tx_init(orchard_tx_packet *tx, t_void *owner, t_u32 port,
                                     t_u8 *base, t_u32 capacity, t_u32 length)
{
    if (!tx || !owner || port > 1 || !base || length < 14 || length > 1514 ||
        capacity < MLAN_MIN_DATA_HEADER_LEN + length ||
        (t_ptr)base % DMA_ALIGNMENT || tx->owner || tx->packet.pdesc)
        return MFALSE;
    tx->owner = owner;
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
    return p->bss_index == *port && *port <= 1 && result == MLAN_STATUS_SUCCESS
        ? MLAN_STATUS_SUCCESS : MLAN_STATUS_FAILURE;
}
#endif
