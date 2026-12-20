// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerCommand.h"
#ifdef ORCHARD_VISIT_REHEARSAL
int orchard_visit_build(const mlan_private *,const mlan_ds_remain_chan *);
int orchard_visit_reply(const mlan_private *,const mlan_ioctl_req *);
#endif

// Offline subset only: one owner, one outstanding request, 20 MHz. The
// scheduler must separately check the country/channel plan and the deadline.
static inline int orchard_dwell_allowed(const mlan_private *peer,
                                        const mlan_ds_remain_chan *cfg)
{
    const mlan_adapter *a = peer ? peer->adapter : MNULL;
    if (!cfg || !orchard_port(a, peer, 1) || a->hw_status != WlanHardwareStatusReady)
        return 0;
#ifdef ORCHARD_VISIT_REHEARSAL
    if (!orchard_visit_build(peer,cfg)) return 0;
#endif
    t_u64 stamp[2];
    orchard_stamp(a, stamp);
    if (!orchard_current(a, peer, stamp))
        return 0;
    // Removal must still be possible after a station link loss.
    if (cfg->remove)
        return cfg->remove == 1 && a->remain_on_channel && !cfg->status &&
               !cfg->channel && !cfg->remain_period && !*(const t_u8 *)&cfg->bandcfg;
    if (!orchard_data_current(a, peer, stamp) || a->remain_on_channel || a->scan_processing ||
        !a->priv[0]->media_connected || !a->priv[0]->port_open || peer->media_connected ||
        cfg->status || !cfg->remain_period || cfg->remain_period > 16)
        return 0;
    const t_u8 ch = cfg->channel;
    return (ch == 6 || ch == 44 || ch == 149) &&
           *(const t_u8 *)&cfg->bandcfg == (ch == 6 ? BAND_2GHZ : BAND_5GHZ);
}

static inline int orchard_dwell_reply(const mlan_private *peer,
                                      const HostCmd_DS_COMMAND *reply,
                                      const mlan_ioctl_req *req)
{
    const t_u8 *sent = orchard_command_pair(peer, reply, req, HostCmd_CMD_802_11_REMAIN_ON_CHANNEL,
                                             S_DS_GEN + sizeof(HostCmd_DS_REMAIN_ON_CHANNEL));
    if (!sent || !req || req->req_id != MLAN_IOCTL_RADIO_CFG || req->bss_index != 1 ||
        req->action != MLAN_ACT_SET || !req->pbuf || req->buf_len < sizeof(mlan_ds_radio_cfg))
        return 0;
    const mlan_ds_radio_cfg *radio = (const mlan_ds_radio_cfg *)req->pbuf;
    const mlan_ds_remain_chan *cfg = &radio->param.remain_chan;
    if (radio->sub_command != MLAN_OID_REMAIN_CHAN_CFG || !orchard_dwell_allowed(peer, cfg))
        return 0;
    const HostCmd_DS_REMAIN_ON_CHANNEL *r = &reply->params.remain_on_chan;
    if (orchard_read16(sent) != (cfg->remove ? HostCmd_ACT_GEN_REMOVE : HostCmd_ACT_GEN_SET) ||
        r->status || r->reserved || r->channel != cfg->channel ||
        *(const t_u8 *)&r->bandcfg != *(const t_u8 *)&cfg->bandcfg ||
        wlan_le32_to_cpu(r->remain_period) != cfg->remain_period)
        return 0;
    for (unsigned i = 0; i < sizeof(*r); ++i)
        if (sent[i] != ((const t_u8 *)r)[i])
            return 0;
#ifdef ORCHARD_VISIT_REHEARSAL
    return orchard_visit_reply(peer,req);
#else
    return 1;
#endif
}
