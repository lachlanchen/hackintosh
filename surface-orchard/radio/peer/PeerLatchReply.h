// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerCommand.h"
#include "PeerMailbox.h"
#ifndef ORCHARD_PEER_LATCH
#error "Only the isolated paired clock build can query the second role"
#endif

static inline int orchard_latch_request(const orchard_probe *p,unsigned i,const mlan_ioctl_req *r)
{
    if (!p || i>=OrchardLatchCount || !p->token || !r) return 0;
    const orchard_peer_latch *edge=&p->prediction.edges[i];
    return r==&edge->request && r->bss_index==1 && r->req_id==MLAN_IOCTL_MISC_CFG &&
        r->action==MLAN_ACT_GET && r->reserved_1==p->token && !r->status_code &&
        !r->buf_len_needed && !r->data_read_written && r->pbuf==(const t_u8 *)&edge->body &&
        r->buf_len==sizeof(edge->body) && edge->body==MLAN_OID_MISC_GET_TSF;
}

/* This is an additional read on the peer BSS, not a station read or
 * an application-supplied IOCTL. Do not relax the station validator. */
static inline orchard_peer_latch *orchard_latch_cell(mlan_private *priv,const mlan_ioctl_req *r)
{
    mlan_adapter *a=priv ? priv->adapter : MNULL;
    if (!a || a->mlan_processing!=MTRUE || a->card_type!=CARD_TYPE_PCIE8897 ||
        a->enable_net_mon || a->surprise_removed || a->pending_clean || priv->bss_index!=1 ||
        priv->mgmt_frame_passthru_mask || priv->port_open || priv->media_connected ||
        priv->tx_pause || priv->bss_type!=MLAN_BSS_TYPE_WIFIDIRECT || priv->bss_num) return MNULL;
    orchard_probe *p=__atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE);
    if (!p || !p->original || __atomic_load_n(&p->box.cancelled,__ATOMIC_ACQUIRE)) return MNULL;
    orchard_prediction *s=&p->prediction;
    const unsigned i=__atomic_load_n(&s->clock_active,__ATOMIC_ACQUIRE)-OrchardLatchBase;
    if (i>=OrchardLatchCount || !s->measure || !s->bracketed || i/2!=s->count ||
        __atomic_load_n(&s->target.phase,__ATOMIC_ACQUIRE)!=
            (i%2 ? OrchardPredictReceived : OrchardPredictLead) ||
        __atomic_load_n(&s->filter.phase,__ATOMIC_ACQUIRE)!=OrchardActionOpen ||
        __atomic_load_n(&s->filter.window,__ATOMIC_ACQUIRE)!=1+i/2 ||
        s->filter.probe!=p->token || p->reads.owner!=a ||
        __atomic_load_n(&s->edges[i].state,__ATOMIC_ACQUIRE)!=OrchardLatchSent ||
        !orchard_latch_request(p,i,r) || !orchard_same_association(a,p->link) ||
        !orchard_data_current(a,priv,p->generation)) return MNULL;
    return &s->edges[i];
}

static inline int orchard_latch_get(mlan_private *priv,HostCmd_DS_COMMAND *cmd,unsigned action,
                                   const mlan_ioctl_req *r,const void *data)
{
    if (!cmd || data || action!=HostCmd_ACT_GEN_GET || !orchard_latch_cell(priv,r)) return 0;
    _Static_assert(sizeof(HostCmd_DS_TSF)==8,"Unexpected TSF command");
    cmd->params.tsf.tsf=0;
    cmd->command=wlan_cpu_to_le16(HostCmd_CMD_GET_TSF);
    cmd->size=wlan_cpu_to_le16(S_DS_GEN+sizeof(HostCmd_DS_TSF));
    return 1;
}

static __attribute__((noinline,unused)) int orchard_latch_reply(mlan_private *priv,const HostCmd_DS_COMMAND *reply,
                                     const mlan_ioctl_req *r)
{
    orchard_peer_latch *edge=orchard_latch_cell(priv,r);
    if (!edge || edge->us || !edge->before_ns || edge->after_ns) return 0;
    const t_u8 *sent=orchard_command_envelope(priv,reply,r,HostCmd_CMD_GET_TSF,
                                               S_DS_GEN+sizeof(HostCmd_DS_TSF));
    if (!sent || !orchard_same_association(priv->adapter,priv->adapter->curr_cmd->orchard_association))
        return 0;
    for (unsigned j=0;j<sizeof(HostCmd_DS_TSF);++j) if (sent[j]) return 0;
    const t_u64 us=wlan_le64_to_cpu(reply->params.tsf.tsf);
    if (!us || us>=(~(t_u64)0)/1000) return 0;
    edge->us=us;
    t_u32 sentState=OrchardLatchSent;
    return __atomic_compare_exchange_n(&edge->state,&sentState,OrchardLatchEcho,0,
                                        __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
}

/* The normal MLAN callback may hold the command lock. No clock access,
 * dispatch or station lookup until the main worker sees a drained bus. */
static inline int orchard_latch_complete(orchard_probe *p,const void *a,
                                          const mlan_ioctl_req *r,mlan_status status)
{
    orchard_prediction *s=&p->prediction;
    unsigned i=0;
    while (i<OrchardLatchCount && r!=&s->edges[i].request) ++i;
    if (i==OrchardLatchCount) return ORCHARD_FOREIGN;
    t_u32 active=OrchardLatchBase+i;
    if (!a || status==MLAN_STATUS_PENDING ||
        __atomic_load_n(&s->clock_active,__ATOMIC_ACQUIRE)!=active || p->reads.owner!=a ||
        !__atomic_compare_exchange_n(&s->clock_active,&active,11,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))
        return ORCHARD_STALE;
    orchard_peer_latch *edge=&s->edges[i];
    const int ok=__atomic_load_n(&edge->state,__ATOMIC_ACQUIRE)==OrchardLatchEcho &&
        status==MLAN_STATUS_SUCCESS && orchard_latch_request(p,i,r) &&
        !__atomic_load_n(&p->box.cancelled,__ATOMIC_ACQUIRE) &&
        __atomic_load_n(&s->target.phase,__ATOMIC_ACQUIRE)==
            (i%2 ? OrchardPredictReceived : OrchardPredictLead);
    __atomic_store_n(&edge->state,ok ? OrchardLatchDone : OrchardLatchFailed,__ATOMIC_RELEASE);
    __atomic_store_n(&s->clock_active,0,__ATOMIC_RELEASE);
    return ORCHARD_DELIVERED;
}
