// SPDX-License-Identifier: GPL-2.0-only
#ifndef ORCHARD_PEER_TRANSMIT_H
#define ORCHARD_PEER_TRANSMIT_H
#include "PeerPacket.h"
#include "PeerSizes.h"
#include "PeerLifetime.h"
#include "PeerTimeline.h"

/* The serialized owner supplies the sequence, verified neighbor and schedule revision. */
static inline int orchard_peer_encode(orchard_tx_packet *tx, mlan_adapter *a,
                                       t_u8 *base, unsigned capacity, const orchard_peer_binding *link,
                                       t_u64 revision, t_u16 sequence, const t_u8 *eth, unsigned bytes)
{
    const t_ptr dst = (t_ptr)base, src = (t_ptr)eth;
    orchard_home_slot slot;
    t_u64 admitted;
    if (!eth || !base || bytes < OrchardOutMin || bytes > OrchardOutMax ||
        (src >= dst ? src - dst < capacity : dst - src < bytes) ||
        eth[12] != 0x86 || eth[13] != 0xdd ||
        !orchard_aw_slot(a, revision, link, &slot) ||
        !orchard_home_current(a, link, &slot, 0, &admitted) ||
        revision != a->orchard_aw.local.revision || !orchard_aw_settled(&a->orchard_aw) ||
        !orchard_peer_datagram(eth, eth + 14, bytes - 14, link->local, link->remote) ||
        !orchard_tx_init(tx, a->pmoal_handle, 1, base, capacity, bytes + 16))
        return 0;
    tx->peer = *link;
    tx->home = slot;
    tx->revision = revision;
    tx->admitted_ns = admitted;
    tx->sequence = sequence;
    t_u8 *frame = base + tx->offset;
    __builtin_memcpy(frame, eth, 12);
    frame[12] = (t_u8)((bytes + 2) >> 8);
    frame[13] = (t_u8)(bytes + 2);
    __builtin_memcpy(frame + 14, orchard_peer_snap, sizeof(orchard_peer_snap));
    frame[24] = (t_u8)sequence;
    frame[25] = (t_u8)(sequence >> 8);
    frame[26] = frame[27] = 0;
    frame[28] = 0x86;
    frame[29] = 0xdd;
    __builtin_memcpy(frame + 30, eth + 14, bytes - 14);
    return 1;
}

static inline int orchard_peer_ready(mlan_adapter *a, const orchard_tx_packet *tx)
{
    if (!tx->port)
        return 1;
    const t_u8 *frame = tx->base + tx->offset;
    return tx->port == 1 && tx->offset == MLAN_MIN_DATA_HEADER_LEN &&
#ifdef ORCHARD_PEER_FULL_RX
           tx->length <= OrchardOutMax+OrchardPeerHeader &&
#endif
           orchard_aw_queued(a, tx) &&
           orchard_peer_frame(frame, tx->length, tx->peer.local, tx->peer.remote) &&
           (frame[24] | (frame[25] << 8)) == tx->sequence;
}

/* Only the two fixture bindings are qualified. No peer submission path
 * exists in the driver. Wi-Fi Direct here identifies a firmware BSS, not AWDL. */
static inline t_bool orchard_tx_route(pmlan_adapter a, pmlan_buffer p, pmlan_private expected)
{
    orchard_tx_packet *tx = a ? orchard_tx_owned(a->pmoal_handle, p) : MNULL;
    if (!tx || tx->port > 1 || p->bss_index != tx->port ||
        a->priv_num > 2 || tx->port >= a->priv_num ||
        p->buf_type != MLAN_BUF_TYPE_DATA || p->pbuf != tx->base ||
        p->data_offset != tx->offset || p->data_len != tx->length ||
        tx->offset != MLAN_MIN_DATA_HEADER_LEN || tx->length < 14 || tx->length > 1514)
        return MFALSE;
    pmlan_private priv = a->priv[tx->port];
    if (!orchard_port(a, priv, tx->port) ||
        priv->intf_hr_len != PCIE_INTF_HEADER_LEN || !priv->ops.process_txpd ||
        (priv->curr_addr[0] & 1))
        return MFALSE;
    const t_u8 *frame = tx->base + tx->offset;
    t_u8 nonzero = 0;
    if (!orchard_peer_ready(a, tx))
        return MFALSE;
    for (unsigned i = 0; i < MLAN_MAC_ADDR_LENGTH; ++i) {
        if (priv->curr_addr[i] != frame[MLAN_MAC_ADDR_LENGTH+i])
            return MFALSE;
        nonzero |= priv->curr_addr[i];
    }
    if (!nonzero)
        return MFALSE;
    if (expected)
        return priv == expected && tx->binding == priv && orchard_data_current(a, priv, tx->epoch) &&
               (p->flags & MLAN_BUF_FLAG_MOAL_TX_BUF) != 0;
    if (tx->binding || p->flags)
        return MFALSE;
    orchard_stamp(a, tx->epoch);
    if (!orchard_data_current(a, priv, tx->epoch))
        return MFALSE;
    tx->binding = priv;
    return MTRUE;
}

/* Match the actual serialized TxPD to the queued Ethernet frame, including
 * alignment padding. Do not infer the frame start from sizeof(TxPD). */
static inline t_bool orchard_tx_descriptor(pmlan_private priv, pmlan_buffer p, const t_u8 *head)
{
    orchard_tx_packet *tx = orchard_tx_owned(priv->adapter->pmoal_handle, p);
    if (!tx || !(p->flags & MLAN_BUF_FLAG_MOAL_TX_BUF) ||
        tx->binding != priv || tx->port != p->bss_index ||
        !orchard_data_current(priv->adapter, priv, tx->epoch) ||
        tx->offset != MLAN_MIN_DATA_HEADER_LEN || tx->length < 14 || tx->length > 1514 ||
        priv->bss_index != tx->port || p->pbuf != tx->base ||
        p->data_offset > tx->offset || tx->offset - p->data_offset <
            PCIE_INTF_HEADER_LEN + Tx_PD_SIZEOF(priv->adapter) ||
        p->data_len != tx->offset - p->data_offset + tx->length ||
        head != tx->base + p->data_offset || (t_ptr)head % DMA_ALIGNMENT ||
        !orchard_peer_ready(priv->adapter, tx))
        return MFALSE;
    const TxPD *pd = (const TxPD *)(head + PCIE_INTF_HEADER_LEN);
    return pd->bss_type == priv->bss_type && pd->bss_num == priv->bss_num &&
           !pd->tx_pkt_type && wlan_le16_to_cpu(pd->tx_pkt_length) == tx->length &&
           wlan_le16_to_cpu(pd->tx_pkt_offset) ==
               tx->offset - p->data_offset - PCIE_INTF_HEADER_LEN;
}
#endif
