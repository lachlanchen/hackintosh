// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerCommand.h"

#ifndef ORCHARD_PEER_FIXTURE
#error "Peer startup is for the offline fixture only"
#endif

/* Initial commands use no IOCTL. A response for the wrong BSS could
 * otherwise make MAC_CONTROL finish both interfaces. Check the original
 * command before MLAN selects a port or strips the return bit. */
static inline int orchard_start_reply(const mlan_adapter *a)
{
    const cmd_ctrl_node *cmd=a->curr_cmd;
    if (a->priv_num!=2 || !cmd || cmd->pioctl_buf || cmd->cmd_flag ||
        !orchard_current(a,cmd->priv,cmd->orchard_cmd) ||
        !orchard_current(a,a->priv[1],cmd->orchard_cmd) ||
        a->ops.intf_header_len!=PCIE_INTF_HEADER_LEN) return 0;
    const mlan_buffer *tx=cmd->cmdbuf, *rx=cmd->respbuf;
    const unsigned off=PCIE_INTF_HEADER_LEN;
    if (!tx || tx!=cmd->pmbuf || !rx || tx==rx || !tx->pbuf || !rx->pbuf ||
        tx->data_offset || tx->data_len<off+S_DS_GEN || tx->data_len>WLAN_UPLD_SIZE ||
        rx->data_offset!=off || rx->data_len<S_DS_GEN || rx->data_len>WLAN_UPLD_SIZE-off ||
        rx->total_pcie_buf_len<rx->data_len+off) return 0;
    const t_u8 *s=tx->pbuf+off, *r=rx->pbuf+off;
    const t_u16 tag=orchard_read16(s+4);
    return orchard_read16(tx->pbuf)==tx->data_len && orchard_read16(tx->pbuf+2)==MLAN_TYPE_CMD &&
           orchard_read16(rx->pbuf)==rx->data_len+off && orchard_read16(rx->pbuf+2)==MLAN_TYPE_CMD &&
           orchard_read16(s)==cmd->cmd_no && orchard_read16(r)==(cmd->cmd_no|HostCmd_RET_BIT) &&
           orchard_read16(s+2)==tx->data_len-off && orchard_read16(r+2)==rx->data_len &&
           orchard_read16(r+4)==tag && !orchard_read16(r+6) &&
           HostCmd_GET_BSS_NO(tag)==cmd->priv->bss_num &&
           HostCmd_GET_BSS_TYPE(tag)==cmd->priv->bss_type;
}

/* Only on the serialized startup path, before any data is published.
 * At most the current command has reached transport, and its reply has
 * already been returned. Never use this for timeouts or live traffic. */
static inline mlan_status orchard_stop_startup(mlan_adapter *a)
{
    a->hw_status=WlanHardwareStatusNotReady;
    wlan_cancel_all_pending_cmd(a,MTRUE);
    for (unsigned i=2;i>0;--i)
        if ((orchard_epoch(a,i-1)&1) && a->priv[i-1]) wlan_free_priv(a->priv[i-1]);
    wlan_init_fw_complete(a);
    return MLAN_STATUS_FAILURE;
}
