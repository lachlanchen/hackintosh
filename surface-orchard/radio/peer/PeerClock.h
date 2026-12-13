// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerCommand.h"

/* Only the associated station's clock. Neither a TSF read nor an AP's
 * beacon supplies the peer clock, window ownership or proof of a retune. */
static inline int orchard_clock_connected(const mlan_private *sta)
{
    const mlan_adapter *a = sta ? sta->adapter : MNULL;
    if (!orchard_port(a, sta, 0) || !(orchard_epoch(a, 0) & 1) ||
        !orchard_same_association(a, orchard_association(a)) ||
        a->hw_status != WlanHardwareStatusReady || a->ps_state != PS_STATE_AWAKE ||
        a->radio_on != MTRUE || a->hs_activated || a->scan_processing ||
        a->remain_on_channel || a->tx_lock_flag || sta->tx_pause ||
        sta->media_connected != MTRUE || sta->bss_mode != MLAN_BSS_MODE_INFRA ||
        sta->port_open != MTRUE || !sta->curr_bss_params.bss_descriptor.channel ||
        sta->curr_bss_params.bss_descriptor.channel > 255)
        return 0;
    const t_u8 *ap = sta->curr_bss_params.bss_descriptor.mac_address;
    static const t_u8 zero[6] = {0};
    return !(ap[0] & 1) && __builtin_memcmp(ap, zero, 6) && __builtin_memcmp(ap, sta->curr_addr, 6);
}

static inline int orchard_clock_request(const mlan_ioctl_req *r)
{
    return r && r->req_id == MLAN_IOCTL_MISC_CFG && !r->bss_index && r->action == MLAN_ACT_GET &&
        !r->status_code && !r->buf_len_needed && r->pbuf && r->buf_len == sizeof(mlan_ds_misc_cfg) &&
        ((const mlan_ds_misc_cfg *)r->pbuf)->sub_command == MLAN_OID_MISC_GET_TSF;
}

static inline int orchard_clock_reply(const mlan_private *sta, const HostCmd_DS_COMMAND *reply,
                                      const mlan_ioctl_req *request)
{
    if (!orchard_clock_connected(sta) || !orchard_clock_request(request) ||
        request->data_read_written || ((const mlan_ds_misc_cfg *)request->pbuf)->param.misc_tsf)
        return 0;
    const t_u8 *sent = orchard_command_envelope(sta, reply, request, HostCmd_CMD_GET_TSF,
                                                S_DS_GEN + sizeof(HostCmd_DS_TSF));
    if (!sent || !orchard_same_association(sta->adapter, sta->adapter->curr_cmd->orchard_association))
        return 0;
    for (unsigned i = 0; i < sizeof(HostCmd_DS_TSF); ++i)
        if (sent[i]) return 0;
    const t_u64 stamp = wlan_le64_to_cpu(reply->params.tsf.tsf);
    return stamp && stamp != ~(t_u64)0;
}
