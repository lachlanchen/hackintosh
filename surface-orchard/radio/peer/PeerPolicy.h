// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerClock.h"
#include "PeerSecondary.h"

#include "PeerPolicyHost.h"

static inline int orchard_policy_ready(const mlan_adapter *a)
{
    return a && orchard_firmware_channel_hint(a)==ORCHARD_BIT_SET &&
        a->priv_num==2 && !a->surprise_removed && !a->pending_clean &&
        !a->enable_net_mon && !a->dfs_repeater && orchard_clock_connected(a->priv[0]) &&
        a->priv[0]->curr_bss_params.bss_descriptor.channel<=165 &&
        orchard_port(a,a->priv[1],1) && !a->priv[1]->media_connected && !a->priv[1]->tx_pause &&
        __builtin_memcmp(a->priv[1]->curr_addr,a->priv[0]->curr_bss_params.bss_descriptor.mac_address,
                         MLAN_MAC_ADDR_LENGTH);
}

static inline int orchard_policy_current(const orchard_policy_query *q,const mlan_adapter *a)
{
    if (!q || !a || q->owner!=a || !q->token || !orchard_policy_ready(a) ||
        !orchard_same_association(a,q->association) || !orchard_data_current(a,a->priv[1],q->epoch))
        return 0;
    const mlan_private *sta=a->priv[0];
    return q->channel==sta->curr_bss_params.bss_descriptor.channel &&
        !__builtin_memcmp(q->ap,sta->curr_bss_params.bss_descriptor.mac_address,sizeof(q->ap)) &&
        !__builtin_memcmp(q->ports[0],sta->curr_addr,sizeof(q->ports[0])) &&
        !__builtin_memcmp(q->ports[1],a->priv[1]->curr_addr,sizeof(q->ports[1]));
}

static inline int orchard_policy_request(const orchard_policy_query *q)
{
    const mlan_ioctl_req *r=&q->request;
    return r->req_id==MLAN_IOCTL_MISC_CFG && r->action==MLAN_ACT_GET &&
        !r->bss_index && !r->status_code && !r->buf_len_needed &&
        r->reserved_1==q->token && r->pbuf==(const t_u8 *)&q->data &&
        r->buf_len==sizeof(q->data) && q->data.sub_command==MLAN_OID_MISC_MULTI_CHAN_POLICY;
}

static inline mlan_ioctl_req *orchard_policy_begin(orchard_policy_query *q,mlan_adapter *a,t_ptr token)
{
    if (!q || q->owner || q->witness || !token || !orchard_policy_ready(a) || a->curr_cmd)
        return MNULL;
    q->owner=a;
    q->token=token;
    orchard_stamp(a,q->epoch);
    q->association=orchard_association(a);
    const mlan_private *sta=a->priv[0];
    q->channel=sta->curr_bss_params.bss_descriptor.channel;
    __builtin_memcpy(q->ap,sta->curr_bss_params.bss_descriptor.mac_address,sizeof(q->ap));
    for (unsigned i=0;i<2;++i)
        __builtin_memcpy(q->ports[i],a->priv[i]->curr_addr,sizeof(q->ports[i]));
    if (!orchard_policy_current(q,a)) return MNULL;
    __builtin_memset(&q->data,0,sizeof(q->data));
    __builtin_memset(&q->request,0,sizeof(q->request));
    q->data.sub_command=MLAN_OID_MISC_MULTI_CHAN_POLICY;
    q->request.req_id=MLAN_IOCTL_MISC_CFG;
    q->request.action=MLAN_ACT_GET;
    q->request.reserved_1=token;
    q->request.pbuf=(t_u8 *)&q->data;
    q->request.buf_len=sizeof(q->data);
    return &q->request;
}

/* The NXP GET callback copies a value without setting a byte count.
 * Establish the wire response before calling it. Only that path can
 * record a completed field, including a legitimate zero (disabled). */
#define ORCHARD_POLICY_SIZE (__builtin_offsetof(mlan_ds_misc_cfg,param.multi_chan_policy)+sizeof(t_u16))
static inline mlan_status orchard_policy_reply(orchard_policy_query *q,mlan_private *sta,
                                               const HostCmd_DS_COMMAND *reply,mlan_ioctl_req *r)
{
    mlan_adapter *a=sta ? sta->adapter : MNULL;
    if (!orchard_policy_current(q,a) || sta!=a->priv[0] || r!=&q->request ||
        !orchard_policy_request(q) || q->witness || r->data_read_written || q->data.param.multi_chan_policy)
        return MLAN_STATUS_FAILURE;
    const t_u8 *sent=orchard_command_pair(sta,reply,r,HostCmd_CMD_MULTI_CHAN_POLICY,
                                        S_DS_GEN+sizeof(HostCmd_DS_MULTI_CHAN_POLICY));
    if (!sent || orchard_read16(sent)!=HostCmd_ACT_GEN_GET || orchard_read16(sent+2) ||
        !orchard_data_current(a,a->priv[1],a->curr_cmd->orchard_cmd) ||
        a->curr_cmd->orchard_association!=q->association) return MLAN_STATUS_FAILURE;
    const t_u16 value=wlan_le16_to_cpu(reply->params.multi_chan_policy.policy);
    if (value>1 || wlan_ret_multi_chan_policy(sta,reply,r)!=MLAN_STATUS_SUCCESS ||
        q->data.param.multi_chan_policy!=value || !orchard_policy_current(q,a))
        return MLAN_STATUS_FAILURE;
    q->witness=value ? ORCHARD_POLICY_ON : ORCHARD_POLICY_OFF;
    r->data_read_written=ORCHARD_POLICY_SIZE;
    return MLAN_STATUS_SUCCESS;
}

static inline unsigned orchard_policy_result(const orchard_policy_query *q,const mlan_adapter *a,
                                           const mlan_ioctl_req *r,t_ptr token,mlan_status status)
{
    if (status!=MLAN_STATUS_SUCCESS || !orchard_policy_current(q,a) || r!=&q->request ||
        !orchard_policy_request(q) || q->token!=token || r->data_read_written!=ORCHARD_POLICY_SIZE ||
        q->data.param.multi_chan_policy>1) return ORCHARD_POLICY_UNKNOWN;
    const unsigned result=q->data.param.multi_chan_policy ? ORCHARD_POLICY_ON : ORCHARD_POLICY_OFF;
    return result==q->witness ? result : ORCHARD_POLICY_UNKNOWN;
}
