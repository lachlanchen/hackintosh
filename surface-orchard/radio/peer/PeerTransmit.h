// SPDX-License-Identifier: GPL-2.0-only
#ifndef ORCHARD_PEER_TRANSMIT_H
#define ORCHARD_PEER_TRANSMIT_H
#include "PeerPacket.h"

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
    if (!priv || priv->adapter != a || priv->bss_index != tx->port ||
        priv->bss_num != 0 || priv->bss_role != MLAN_BSS_ROLE_STA ||
        priv->bss_type != (tx->port ? MLAN_BSS_TYPE_WIFIDIRECT : MLAN_BSS_TYPE_STA) ||
        priv->frame_type != MLAN_DATA_FRAME_TYPE_ETH_II ||
        priv->intf_hr_len != PCIE_INTF_HEADER_LEN || !priv->ops.process_txpd ||
        (priv->curr_addr[0] & 1))
        return MFALSE;
    const t_u8 *frame = tx->base + tx->offset;
    t_u8 nonzero = 0, primary = 0, distinct = 0;
    if (tx->port && (!a->priv[0] || a->priv[0]->adapter != a ||
        a->priv[0]->bss_type != MLAN_BSS_TYPE_STA || a->priv[0]->bss_index != 0 ||
        a->priv[0]->bss_num || a->priv[0]->bss_role != MLAN_BSS_ROLE_STA ||
        (a->priv[0]->curr_addr[0] & 1) ||
        frame[12] != 0x86 || frame[13] != 0xdd))
        return MFALSE;
    for (unsigned i = 0; i < MLAN_MAC_ADDR_LENGTH; ++i) {
        if (priv->curr_addr[i] != frame[MLAN_MAC_ADDR_LENGTH+i])
            return MFALSE;
        nonzero |= priv->curr_addr[i];
        if (tx->port) {
            primary |= a->priv[0]->curr_addr[i];
            distinct |= priv->curr_addr[i] ^ a->priv[0]->curr_addr[i];
        }
    }
    if (!nonzero || (tx->port && (!primary || !distinct)))
        return MFALSE;
    if (expected)
        return priv == expected && tx->binding == priv &&
               (p->flags & MLAN_BUF_FLAG_MOAL_TX_BUF) != 0;
    if (tx->binding || p->flags)
        return MFALSE;
    tx->binding = priv;
    return MTRUE;
}

/* Match the actual serialized TxPD to the queued Ethernet frame, including
 * alignment padding. Do not infer the frame start from sizeof(TxPD). */
static inline t_bool orchard_tx_descriptor(pmlan_private priv, pmlan_buffer p, const t_u8 *head)
{
    orchard_tx_packet *tx = orchard_tx_owned(priv->adapter->pmoal_handle, p);
    if (!tx || tx->binding != priv || tx->port != p->bss_index ||
        priv->bss_index != tx->port || p->pbuf != tx->base ||
        p->data_offset > tx->offset || tx->offset - p->data_offset <
            PCIE_INTF_HEADER_LEN + Tx_PD_SIZEOF(priv->adapter) ||
        p->data_len != tx->offset - p->data_offset + tx->length ||
        head != tx->base + p->data_offset || (t_ptr)head % DMA_ALIGNMENT)
        return MFALSE;
    const TxPD *pd = (const TxPD *)(head + PCIE_INTF_HEADER_LEN);
    return pd->bss_type == priv->bss_type && pd->bss_num == priv->bss_num &&
           !pd->tx_pkt_type && wlan_le16_to_cpu(pd->tx_pkt_length) == tx->length &&
           wlan_le16_to_cpu(pd->tx_pkt_offset) ==
               tx->offset - p->data_offset - PCIE_INTF_HEADER_LEN;
}
#endif
