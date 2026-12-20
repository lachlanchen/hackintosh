// SPDX-License-Identifier: GPL-2.0-only
#include "mlan.h"
#include "mlan_init.h"
#include "mlan_join.h"
#include "mlan_util.h"
#include "mlan_fw.h"
#include "mlan_main.h"
#include "PeerVisitWire.h"
#include "PeerPolicyWorker.h"
#include "PeerDwell.h"
#include "PeerVisitEvidence.h"

/* Execute only on the serialized MLAN worker, except for the completion
 * latch. SET and REMOVE have separate mailbox addresses and one origin.
 * A confirmed policy alone is not a schedule or an arrival measurement. */
static inline t_u32 orchard_visit_phase(const orchard_visit_cell *cell)
{
    return __atomic_load_n(&cell->phase,__ATOMIC_ACQUIRE);
}

static inline int orchard_visit_move(orchard_visit_cell *cell,t_u32 expected,t_u32 next)
{
    return __atomic_compare_exchange_n(&cell->phase,&expected,next,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
}

static inline int orchard_visit_shape(const orchard_visit_wire *w,const mlan_ioctl_req *r,
                                      const t_u8 *body,unsigned remove,t_u32 written)
{
    if (!r || !body || r->pbuf!=body || r->buf_len!=sizeof(mlan_ds_radio_cfg) ||
        r->req_id!=MLAN_IOCTL_RADIO_CFG || r->action!=MLAN_ACT_SET || r->bss_index!=1 ||
        !w->token || r->reserved_1!=w->token || r->status_code || r->buf_len_needed ||
        r->data_read_written!=written) return 0;
    const mlan_ds_radio_cfg *cfg=(const mlan_ds_radio_cfg *)body;
    const mlan_ds_remain_chan *ch=&cfg->param.remain_chan;
    const unsigned target=remove ? 0 : w->channel;
    return cfg->sub_command==MLAN_OID_REMAIN_CHAN_CFG && ch->remove==remove && !ch->status &&
        ch->channel==target && ch->remain_period==(remove ? 0 : w->period) &&
        *(const t_u8 *)&ch->bandcfg==(target>14 ? BAND_5GHZ : BAND_2GHZ);
}

int orchard_visit_admit(mlan_adapter *a,const mlan_ioctl_req *r)
{
    if (!a || a->mlan_processing!=MTRUE || a->hw_status!=WlanHardwareStatusReady ||
        a->surprise_removed || a->pending_clean || a->card_type!=CARD_TYPE_PCIE8897 ||
        a->radio_on!=MTRUE || a->ps_state!=PS_STATE_AWAKE || a->hs_activated ||
        a->priv_num!=2 || a->enable_net_mon) return 0;
    const orchard_policy_query *q=&a->orchard_policy;
    const orchard_visit_wire *w=&q->visit;
    const unsigned remove=r==&w->cell[1].request;
    const orchard_visit_cell *cell=&w->cell[remove];
    if (w->expired || r!=&cell->request || orchard_visit_phase(cell)!=ORCHARD_VISIT_SENT ||
        !orchard_visit_shape(w,r,(const t_u8 *)&cell->payload,remove,0) ||
        !orchard_visit_shape(w,w->origin,w->body,remove,0) ||
        q->owner!=a || !orchard_current(a,a->priv[1],q->epoch)) return 0;
    /* A lost association still needs cleanup on the original live ports. */
    if (remove) return a->remain_on_channel==MTRUE &&
        orchard_visit_phase(&w->cell[0])==ORCHARD_VISIT_DRAINED;
    const orchard_secondary *s=__atomic_load_n(&a->orchard_secondary_owner,__ATOMIC_ACQUIRE);
    t_u64 now=0;
    return orchard_policy_phase(q)==ORCHARD_POLICY_ENABLED && w->home==q->channel &&
        w->home!=w->channel && (w->channel==6 || w->channel==44 || w->channel==149) &&
        w->period && w->period<=16 && orchard_policy_owner(a,s,&now) &&
        now>=w->submitted[0] && now>=q->token && now-q->token<250000000 &&
        orchard_policy_result(q,a,&q->request,q->token,MLAN_STATUS_SUCCESS)==ORCHARD_POLICY_ON;
}

int orchard_visit_build(const mlan_private *peer,const mlan_ds_remain_chan *cfg)
{
    mlan_adapter *a=peer->adapter;
    if (cfg->remove>1) return 0;
    const orchard_visit_cell *cell=&a->orchard_policy.visit.cell[cfg->remove];
    return cfg==&cell->payload.param.remain_chan && orchard_visit_admit(a,&cell->request);
}

/* Last check after the command is serialized, before the PCIe DMA map.
 * Never delay a late reply here: an already dispatched SET needs to drain. */
int orchard_visit_dispatch(t_void *adapter,const mlan_buffer *p)
{
    mlan_adapter *a=adapter;
    const cmd_ctrl_node *n=a ? a->curr_cmd : MNULL;
    if (!n) return 0;
    orchard_visit_wire *w=&a->orchard_policy.visit;
    const mlan_ioctl_req *r=n->pioctl_buf;
    const unsigned remove=r==&w->cell[1].request;
    const unsigned code=HostCmd_CMD_802_11_REMAIN_ON_CHANNEL;
    /* MLAN has just assigned cmd_no from the serialized header. Station
     * commands do not have to use the visit's fixed buffer offset. */
    if (r!=&w->cell[remove].request) return n->cmd_no!=code;
    const unsigned size=S_DS_GEN+sizeof(HostCmd_DS_REMAIN_ON_CHANNEL);
    if (!p || !p->pbuf || p->data_offset || p->data_len!=PCIE_INTF_HEADER_LEN+size ||
        n->cmdbuf!=p || n->priv!=a->priv[1] ||
        n->cmd_no!=code || (n->cmd_flag&(CMD_F_CANCELED|CMD_F_HOSTCMD)) || w->dispatched[remove] ||
        !orchard_visit_admit(a,r) || !orchard_current(a,n->priv,n->orchard_cmd) ||
        (!remove && (!orchard_same_association(a,n->orchard_association) ||
                     !orchard_visit_quiet(a)))) return 0;
    const t_u8 *header=p->pbuf+PCIE_INTF_HEADER_LEN;
    const t_u16 tag=orchard_read16(header+4);
    const t_u8 *raw=header+S_DS_GEN;
    const HostCmd_DS_REMAIN_ON_CHANNEL *wire=(const HostCmd_DS_REMAIN_ON_CHANNEL *)raw;
    const mlan_ds_remain_chan *cfg=&w->cell[remove].payload.param.remain_chan;
    t_u64 now=0;
    if (orchard_read16(header)!=code || orchard_read16(header+2)!=size || orchard_read16(header+6) ||
        tag!=HostCmd_SET_SEQ_NO_BSS_INFO(a->seq_num,n->priv->bss_num,n->priv->bss_type) ||
        orchard_read16(raw)!=(remove ? HostCmd_ACT_GEN_REMOVE : HostCmd_ACT_GEN_SET) ||
        wire->status || wire->reserved || wire->channel!=cfg->channel ||
        *(const t_u8 *)&wire->bandcfg!=*(const t_u8 *)&cfg->bandcfg ||
        wlan_le32_to_cpu(wire->remain_period)!=cfg->remain_period ||
        !orchard_clock_now(a,&now) || now<w->submitted[remove] || now/1000>=w->limit_us[remove])
        return 0;
    w->dispatched[remove]=now;
    return 1;
}

int orchard_visit_reply(const mlan_private *peer,const mlan_ioctl_req *r)
{
    mlan_adapter *a=peer->adapter;
    orchard_visit_wire *w=&a->orchard_policy.visit;
    const unsigned remove=r==&w->cell[1].request;
    const cmd_ctrl_node *node=a->curr_cmd;
    return node && w->dispatched[remove] && orchard_visit_admit(a,r) &&
        (remove || orchard_same_association(a,node->orchard_association)) &&
        orchard_visit_move(&w->cell[remove],ORCHARD_VISIT_SENT,ORCHARD_VISIT_REPLIED);
}

/* Only at the worker boundary, never under the command lock. MLAN's
 * WMM selector skips closed ports, which need not have empty queues. */
int orchard_visit_quiet(t_void *adapter)
{
    mlan_adapter *a=adapter;
    if (!a || !a->pmoal_handle || a->mlan_processing!=MTRUE || a->priv_num!=2 ||
        !a->pcard_pcie || a->card_type!=CARD_TYPE_PCIE8897 || a->data_sent ||
        a->tx_lock_flag || a->scan_processing || a->hs_activated || a->pending_clean ||
        a->surprise_removed || a->ps_state!=PS_STATE_AWAKE || a->radio_on!=MTRUE ||
        !a->callbacks.moal_spin_lock || !a->callbacks.moal_spin_unlock ||
        wlan_is_tx_pending(a) || wlan_is_rx_pending(a) ||
        !a->bypass_pkt_count.plock || !wlan_bypass_tx_list_empty(a)) return 0;
    for (unsigned i=0;i<2;++i) {
        mlan_private *p=a->priv[i];
        if (!orchard_port(a,p,i) || p->tx_pause || !p->wmm.tx_pkts_queued.plock ||
            util_scalar_read(a->pmoal_handle,&p->wmm.tx_pkts_queued,
                             a->callbacks.moal_spin_lock,a->callbacks.moal_spin_unlock)) return 0;
    }
    const orchard_policy_query *q=&a->orchard_policy;
    return q->owner==a && orchard_same_association(a,q->association) &&
        orchard_data_current(a,a->priv[1],q->epoch) &&
        !__builtin_memcmp(a->priv[0]->curr_addr,q->ports[0],sizeof(q->ports[0])) &&
        !__builtin_memcmp(a->priv[1]->curr_addr,q->ports[1],sizeof(q->ports[1])) &&
        !__builtin_memcmp(a->priv[0]->curr_bss_params.bss_descriptor.mac_address,q->ap,sizeof(q->ap)) &&
        a->priv[0]->media_connected==MTRUE && a->priv[0]->port_open==MTRUE &&
        a->priv[0]->curr_bss_params.bss_descriptor.channel==a->orchard_policy.channel &&
        !a->priv[1]->media_connected;
}

int orchard_visit_submit(t_void *adapter,const mlan_ioctl_req *r,t_u32 home,t_u64 issued_us,
                         t_u64 limit_us)
{
    mlan_adapter *a=adapter;
    t_u64 now=0;
    if (!a || !r || !home || !r->pbuf || r->buf_len!=sizeof(mlan_ds_radio_cfg) ||
        !orchard_commands_drained(a,MTRUE) || !orchard_clock_now(a,&now) ||
        !issued_us || issued_us>now/1000 || now/1000>=limit_us || limit_us-issued_us>16384) return 0;
    const mlan_ds_radio_cfg *cfg=(const mlan_ds_radio_cfg *)r->pbuf;
    const mlan_ds_remain_chan *ch=&cfg->param.remain_chan;
    const unsigned remove=ch->remove;
    orchard_visit_wire *w=&a->orchard_policy.visit;
    if (w->expired || remove>1 || r==&w->cell[0].request || r==&w->cell[1].request ||
        orchard_visit_phase(&w->cell[remove])!=ORCHARD_VISIT_EMPTY) return 0;
    orchard_visit_cell *cell=&w->cell[remove];
    if (remove) {
        if (r!=w->origin || r->pbuf!=w->body || w->home!=home || !w->dispatched[0] || now<w->dispatched[0] ||
            orchard_visit_phase(&w->cell[0])!=ORCHARD_VISIT_DRAINED) return 0;
    } else {
        if (w->origin || !orchard_visit_quiet(a)) return 0;
        w->origin=r;
        w->body=r->pbuf;
        w->token=r->reserved_1;
        w->home=home;
        w->channel=ch->channel;
        w->period=ch->remain_period;
    }
    if (!orchard_visit_shape(w,r,w->body,remove,0)) return 0;
    w->submitted[remove]=now;
    w->limit_us[remove]=limit_us;
    cell->request=*r;
    cell->payload=*cfg;
    cell->request.pbuf=(t_u8 *)&cell->payload;
    __atomic_store_n(&cell->phase,ORCHARD_VISIT_SENT,__ATOMIC_RELEASE);
    if (orchard_visit_admit(a,&cell->request) &&
        mlan_ioctl(a,&cell->request)==MLAN_STATUS_PENDING) return 1;
    __atomic_store_n(&cell->phase,ORCHARD_VISIT_FAILED,__ATOMIC_RELEASE);
    return 0;
}

/* MOAL can be under the command lock. Latch the terminal status only;
 * never inspect a recycled command node or call back into the scheduler. */
int orchard_visit_return(t_void *adapter,const mlan_ioctl_req *r,mlan_status status)
{
    mlan_adapter *a=adapter;
    if (!a || !r) return 0;
    orchard_visit_wire *w=&a->orchard_policy.visit;
    orchard_visit_cell *cell=&w->cell[r==&w->cell[1].request];
    if (r!=&cell->request) return 0;
    const t_u32 phase=orchard_visit_phase(cell);
    if (phase==ORCHARD_VISIT_EMPTY) return 0;
    if (phase==ORCHARD_VISIT_SENT || phase==ORCHARD_VISIT_REPLIED)
        orchard_visit_move(cell,phase,phase==ORCHARD_VISIT_REPLIED && status==MLAN_STATUS_SUCCESS ?
            ORCHARD_VISIT_RETURNED : ORCHARD_VISIT_FAILED);
    return 1;
}

int orchard_visit_drain(t_void *adapter,mlan_ioctl_req *r,t_u32 remove,t_u64 *processed_us)
{
    mlan_adapter *a=adapter;
    if (!a || !r || !processed_us || remove>1) return ORCHARD_VISIT_REJECTED;
    orchard_visit_wire *w=&a->orchard_policy.visit;
    orchard_visit_cell *cell=&w->cell[remove];
    const t_u32 phase=orchard_visit_phase(cell);
    if (r!=w->origin || phase==ORCHARD_VISIT_EMPTY || phase==ORCHARD_VISIT_DRAINED)
        return ORCHARD_VISIT_REJECTED;
    if ((phase!=ORCHARD_VISIT_RETURNED && phase!=ORCHARD_VISIT_FAILED) ||
        !orchard_commands_drained(a,MTRUE)) return ORCHARD_VISIT_PENDING;
    t_u64 now=0;
    if (w->expired || phase!=ORCHARD_VISIT_RETURNED || !w->dispatched[remove] ||
        !orchard_current(a,a->priv[1],a->orchard_policy.epoch) ||
        a->remain_on_channel!=(remove ? MFALSE : MTRUE) ||
        !orchard_visit_shape(w,r,w->body,remove,0) ||
        !orchard_visit_shape(w,&cell->request,(const t_u8 *)&cell->payload,remove,sizeof(cell->payload)) ||
        !orchard_clock_now(a,&now) || now<w->dispatched[remove] || now/1000<*processed_us ||
        !orchard_visit_move(cell,ORCHARD_VISIT_RETURNED,ORCHARD_VISIT_DRAINED)) {
        __atomic_store_n(&cell->phase,ORCHARD_VISIT_FAILED,__ATOMIC_RELEASE);
        return ORCHARD_VISIT_REJECTED;
    }
    *processed_us=now/1000;
    r->data_read_written=sizeof(cell->payload);
    return ORCHARD_VISIT_CONFIRMED;
}

int orchard_visit_expired(t_void *adapter)
{
    const mlan_adapter *a=adapter;
    return !a || a->mlan_processing!=MTRUE || a->orchard_policy.visit.expired;
}

/* Convert each independent latch outwards, using the inside edge of
 * its device interval. orchard_rx_bounds combines both projections. */
static int visit_latch(orchard_rx_latch *out,const orchard_cross_event *e,int right,t_u32 ppm)
{
    const t_u64 period=e->stamp.period_ns, lo=e->stamp.early_ns, hi=e->stamp.late_ns;
    const t_u64 wrap=(t_u64)1<<32;
    if (!lo || hi<=lo || hi-lo>1000000 || e->era_ns>~(t_u64)0-hi ||
        (period ? ((period!=wrap && period!=wrap*1000) || lo>period || e->era_ns%period) : e->era_ns) ||
        !e->before_ns || e->after_ns<=e->before_ns || e->after_ns-e->before_ns>1000000) return 0;
    const t_u64 margin=orchard_rx_upper(hi-lo,ppm);
    t_u64 early=e->before_ns/1000,late=e->after_ns/1000+(e->after_ns%1000!=0);
    if (right) {
        if (early<=margin) return 0;
        early-=margin;
    } else late+=margin;
    if (late-early>1000) return 0;
    *out=(orchard_rx_latch){e->binding,e->era_ns+(right ? lo : hi),early,late,period,e->generation};
    return 1;
}

int orchard_visit_observe(t_void *adapter,t_ptr token,orchard_visit_evidence *s,orchard_visit_notice *out)
{
    mlan_adapter *a=adapter;
    if (!out) return 0;
    *out=(orchard_visit_notice){0};
    if (!a || !s || s->owner!=a || a->mlan_processing!=MTRUE) return 0;
    const orchard_visit_evidence v=*s;
    *s=(orchard_visit_evidence){0};
    const orchard_cross_event *x=&v.first,*y=&v.last;
    const orchard_visit_wire *w=&a->orchard_policy.visit;
    t_u64 now=0,early=0,late=0;
    orchard_rx_latch first,last;
    if (v.token!=token || !v.ppm || v.ppm>1000 || !x->serial || !x->generation ||
        y->serial<=x->serial || y->generation!=x->generation ||
        !orchard_visit_listening(a,&x->binding,token,v.returning) ||
        __builtin_memcmp(v.country,a->country_code,sizeof(v.country)) ||
        x->before_ns<=w->dispatched[v.returning] || x->after_ns>=v.copied_ns || v.copied_ns>=y->before_ns ||
        !visit_latch(&first,x,0,v.ppm) || !visit_latch(&last,y,1,v.ppm) ||
        !orchard_rx_bounds(v.received,&first,&last,&x->binding,v.ppm,&early,&late) ||
        !orchard_clock_now(a,&now) || y->after_ns>now ||
        (!v.returning && now-w->dispatched[0]>=(t_u64)w->period*1000000) ||
        early<=x->after_ns/1000 || late>v.copied_ns/1000) return 0;
    const orchard_cross_event *e=v.returning ? x : y;
    *out=(orchard_visit_notice){.early_us=early,.late_us=late,.consumed_us=now/1000,
        .edge={e->generation,e->serial,e->stamp.period_ns,e->era_ns+e->stamp.early_ns,
               e->era_ns+e->stamp.late_ns,e->before_ns,e->after_ns,v.ppm},.advertised_home=v.announced,
        .channel=v.returning ? (t_u8)w->home : x->binding.channel,.returning=v.returning};
    return 1;
}

int orchard_visit_now(t_void *adapter,t_u64 *at)
{
    mlan_adapter *a=adapter;
    t_u64 now=0;
    if (!a || a->mlan_processing!=MTRUE || !at || !*at || !orchard_clock_now(a,&now) ||
        *at>now/1000) return 0;
    *at=now/1000;
    return 1;
}

int orchard_visit_receipt(t_void *adapter,t_u32 home,t_u32 returning,t_u64 earliest,t_u64 *consumed)
{
    mlan_adapter *a=adapter;
    if (!a || a->mlan_processing!=MTRUE || returning>1 || !consumed ||
        earliest>*consumed || (returning && !orchard_commands_drained(a,MTRUE))) return 0;
    const orchard_policy_query *q=&a->orchard_policy;
    const orchard_visit_wire *w=&q->visit;
    const t_u64 sent=w->dispatched[returning];
    const t_u32 phase=orchard_visit_phase(&w->cell[returning]);
    return !w->expired && w->home==home && q->channel==home && sent && earliest>sent/1000 &&
        (phase==ORCHARD_VISIT_DRAINED || (!returning && phase==ORCHARD_VISIT_SENT)) &&
        (returning ? orchard_policy_current(q,a) : !w->submitted[1] && orchard_visit_quiet(a)) &&
        orchard_visit_now(a,consumed);
}
