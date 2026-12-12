// SPDX-License-Identifier: GPL-2.0-only
#pragma once
// PCIe-only experiment. MLAN strips the return bit before dispatching a
// command. Match its original per-command tag, not the adapter's latest
// counter, which can also advance during the power-management handshake.
static inline t_u16 orchard_read16(const t_u8 *p)
{
    return (t_u16)(p[0] | (p[1] << 8));
}

static inline int orchard_valid_address(const t_u8 *a)
{
    return !(a[0] & 1) && (a[0] | a[1] | a[2] | a[3] | a[4] | a[5]);
}

static inline int orchard_address_request(const mlan_private *priv,
                                          const mlan_ioctl_req *request, t_u16 action)
{
    if (!priv || !request || request->req_id != MLAN_IOCTL_BSS ||
        request->bss_index != priv->bss_index || !request->pbuf ||
        request->buf_len < sizeof(mlan_ds_bss))
        return 0;
    const mlan_ds_bss *bss = (const mlan_ds_bss *)request->pbuf;
    if (bss->sub_command != MLAN_OID_BSS_MAC_ADDR)
        return 0;
    return (action == HostCmd_ACT_GEN_GET && request->action == MLAN_ACT_GET) ||
           (action == HostCmd_ACT_GEN_SET && request->action == MLAN_ACT_SET &&
            orchard_valid_address((const t_u8 *)&bss->param.mac_addr));
}

static inline int orchard_address_reply(const mlan_private *priv,
                                        const HostCmd_DS_COMMAND *reply,
                                        const mlan_ioctl_req *request)
{
    const mlan_adapter *adapter = priv ? priv->adapter : MNULL;
    const cmd_ctrl_node *node = adapter ? adapter->curr_cmd : MNULL;
    const unsigned size = S_DS_GEN + sizeof(HostCmd_DS_802_11_MAC_ADDRESS);
    if (!node || !reply || node->pioctl_buf != request || node->priv != priv ||
        node->cmd_no != HostCmd_CMD_802_11_MAC_ADDRESS ||
        (node->cmd_flag & (CMD_F_CANCELED | CMD_F_HOSTCMD)) ||
        adapter->priv_num > MLAN_MAX_BSS_NUM ||
        priv->bss_index >= adapter->priv_num || adapter->priv[priv->bss_index] != priv)
        return 0;

    t_u16 action = HostCmd_ACT_GEN_GET;
    if (request) {
        if (request->action == MLAN_ACT_SET)
            action = HostCmd_ACT_GEN_SET;
        if (!orchard_address_request(priv, request, action))
            return 0;
    } else if (adapter->hw_status != WlanHardwareStatusInitializing ||
               adapter->last_init_cmd != node->cmd_no || !priv->bss_index || priv->bss_virtual) {
        // wlan_ops_sta_init_cmd issues one internal GET for each subsequent physical BSS.
        return 0;
    }
    const mlan_buffer *tx = node->cmdbuf, *rx = node->respbuf;
    if (!tx || !rx || !tx->pbuf || !rx->pbuf || node->pmbuf != tx ||
        adapter->ops.intf_header_len != PCIE_INTF_HEADER_LEN ||
        tx->data_offset != 0 || tx->data_len != size + PCIE_INTF_HEADER_LEN ||
        rx->data_offset != PCIE_INTF_HEADER_LEN || rx->data_len != size ||
        rx->total_pcie_buf_len < PCIE_INTF_HEADER_LEN + size ||
        rx->pbuf + rx->data_offset != (const t_u8 *)reply)
        return 0;

    const t_u8 *sent = tx->pbuf + PCIE_INTF_HEADER_LEN;
    const t_u16 tag = orchard_read16(sent + 4);
    if (orchard_read16(tx->pbuf) != tx->data_len || orchard_read16(tx->pbuf + 2) != MLAN_TYPE_CMD ||
        orchard_read16(rx->pbuf) != rx->data_offset + size ||
        orchard_read16(sent) != HostCmd_CMD_802_11_MAC_ADDRESS ||
        orchard_read16(sent + 2) != size || orchard_read16(sent + S_DS_GEN) != action ||
        HostCmd_GET_BSS_TYPE(tag) != priv->bss_type || HostCmd_GET_BSS_NO(tag) != priv->bss_num ||
        reply->command != HostCmd_CMD_802_11_MAC_ADDRESS || reply->size != size ||
        reply->seq_num != tag || reply->result != HostCmd_RESULT_OK ||
        wlan_le16_to_cpu(reply->params.mac_addr.action) != action)
        return 0;
    const t_u8 *a = reply->params.mac_addr.mac_addr;
    if (action == HostCmd_ACT_GEN_SET) {
        const t_u8 *requested = sent + S_DS_GEN + sizeof(t_u16);
        const mlan_ds_bss *bss = (const mlan_ds_bss *)request->pbuf;
        const t_u8 *pending = (const t_u8 *)&bss->param.mac_addr;
        for (unsigned i = 0; i < MLAN_MAC_ADDR_LENGTH; ++i)
            if (a[i] != requested[i] || pending[i] != requested[i])
                return 0;
    }
    return orchard_valid_address(a);
}
