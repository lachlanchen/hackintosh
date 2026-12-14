// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#ifndef ORCHARD_SINGLE_STATION
#include "PeerLifetime.h"
#endif
// PCIe-only experiment. MLAN strips the return bit before dispatching a
// command. Match its original per-command tag, not the adapter's latest
// counter, which can also advance during the power-management handshake.
static inline t_u16 orchard_read16(const t_u8 *p)
{
    return (t_u16)(p[0] | (p[1] << 8));
}

static inline const t_u8 *orchard_command_envelope(const mlan_private *priv,
                                                   const HostCmd_DS_COMMAND *reply,
                                                   const mlan_ioctl_req *request,
                                                   t_u16 command, unsigned size)
{
    const mlan_adapter *adapter = priv ? priv->adapter : MNULL;
    const cmd_ctrl_node *node = adapter ? adapter->curr_cmd : MNULL;
    if (size < S_DS_GEN + 2 || size > sizeof(*reply) || !node || !reply ||
        node->pioctl_buf != request || node->priv != priv ||
#ifdef ORCHARD_SINGLE_STATION
        adapter->priv_num != 1 || adapter->priv[0] != priv || priv->bss_index ||
        priv->bss_type != MLAN_BSS_TYPE_STA || priv->bss_role != MLAN_BSS_ROLE_STA ||
        priv->bss_num || priv->bss_virtual || priv->frame_type != MLAN_DATA_FRAME_TYPE_ETH_II ||
#else
        !orchard_current(adapter, priv, node->orchard_cmd) ||
#endif
        node->cmd_no != command ||
        (node->cmd_flag & (CMD_F_CANCELED | CMD_F_HOSTCMD)))
        return MNULL;

    const mlan_buffer *tx = node->cmdbuf, *rx = node->respbuf;
    if (!tx || !rx || !tx->pbuf || !rx->pbuf || tx == rx ||
        node->pmbuf != tx ||
        adapter->ops.intf_header_len != PCIE_INTF_HEADER_LEN ||
        tx->data_offset != 0 || tx->data_len != size + PCIE_INTF_HEADER_LEN ||
        rx->data_offset != PCIE_INTF_HEADER_LEN || rx->data_len != size ||
        rx->total_pcie_buf_len < PCIE_INTF_HEADER_LEN + size)
        return MNULL;
    const t_ptr src = (t_ptr)tx->pbuf, dst = (t_ptr)rx->pbuf;
    if (src > (t_ptr)-1 - tx->data_len || dst > (t_ptr)-1 - tx->data_len ||
        (src < dst ? dst - src : src - dst) < tx->data_len ||
        dst + rx->data_offset != (t_ptr)reply)
        return MNULL;

    const t_u8 *sent = tx->pbuf + PCIE_INTF_HEADER_LEN;
    const t_u16 tag = orchard_read16(sent + 4);
    if (orchard_read16(tx->pbuf) != tx->data_len || orchard_read16(tx->pbuf + 2) != MLAN_TYPE_CMD ||
        orchard_read16(rx->pbuf) != rx->data_offset + size ||
        orchard_read16(sent) != command || orchard_read16(sent + 2) != size ||
        orchard_read16(sent + 6) != HostCmd_RESULT_OK ||
        HostCmd_GET_BSS_TYPE(tag) != priv->bss_type || HostCmd_GET_BSS_NO(tag) != priv->bss_num ||
        reply->command != command || reply->size != size ||
        reply->seq_num != tag || reply->result != HostCmd_RESULT_OK)
        return MNULL;
    return sent + S_DS_GEN;
}

/* SET/GET action echoes exist in the address and dwell bodies, not in
 * GET_TSF, whose very first byte is part of the clock reading. */
static inline const t_u8 *orchard_command_pair(const mlan_private *priv,
                                               const HostCmd_DS_COMMAND *reply,
                                               const mlan_ioctl_req *request,
                                               t_u16 command, unsigned size)
{
    const t_u8 *sent = orchard_command_envelope(priv, reply, request, command, size);
    if (!sent || orchard_read16((const t_u8 *)reply + S_DS_GEN) != orchard_read16(sent))
        return MNULL;
    return sent;
}
