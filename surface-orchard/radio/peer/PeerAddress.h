// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerCommand.h"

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
    const t_u8 *sent = orchard_command_pair(priv, reply, request, HostCmd_CMD_802_11_MAC_ADDRESS,
                                             S_DS_GEN + sizeof(HostCmd_DS_802_11_MAC_ADDRESS));
    if (!sent)
        return 0;
    const mlan_adapter *adapter = priv->adapter;
    t_u16 action = HostCmd_ACT_GEN_GET;
    if (request) {
        if (request->action == MLAN_ACT_SET)
            action = HostCmd_ACT_GEN_SET;
        if (!orchard_address_request(priv, request, action))
            return 0;
    } else if (adapter->hw_status != WlanHardwareStatusInitializing ||
               adapter->last_init_cmd != HostCmd_CMD_802_11_MAC_ADDRESS || !priv->bss_index || priv->bss_virtual) {
        // wlan_ops_sta_init_cmd issues one internal GET for each subsequent physical BSS.
        return 0;
    }
    if (orchard_read16(sent) != action)
        return 0;
    const t_u8 *a = reply->params.mac_addr.mac_addr;
    /* A readback after startup is not a request to change an interface.
     * Reject a different address before MLAN updates its live cache. The
     * internal GET above still discovers the secondary startup address. */
    if (request && action == HostCmd_ACT_GEN_GET && orchard_valid_address(priv->curr_addr) &&
        __builtin_memcmp(priv->curr_addr, a, MLAN_MAC_ADDR_LENGTH))
        return 0;
    if (action == HostCmd_ACT_GEN_SET) {
        const t_u8 *requested = sent + sizeof(t_u16);
        const mlan_ds_bss *bss = (const mlan_ds_bss *)request->pbuf;
        const t_u8 *pending = (const t_u8 *)&bss->param.mac_addr;
        for (unsigned i = 0; i < MLAN_MAC_ADDR_LENGTH; ++i)
            if (a[i] != requested[i] || pending[i] != requested[i])
                return 0;
    }
    return orchard_valid_address(a);
}
