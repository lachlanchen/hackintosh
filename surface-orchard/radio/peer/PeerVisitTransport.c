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
    if (r!=&cell->request || orchard_visit_phase(cell)!=ORCHARD_VISIT_SENT ||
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

int orchard_visit_reply(const mlan_private *peer,const mlan_ioctl_req *r)
{
    mlan_adapter *a=peer->adapter;
    orchard_visit_wire *w=&a->orchard_policy.visit;
    const unsigned remove=r==&w->cell[1].request;
    const cmd_ctrl_node *node=a->curr_cmd;
    return node && orchard_visit_admit(a,r) &&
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
    return orchard_same_association(a,a->orchard_policy.association) &&
        orchard_current(a,a->priv[1],a->orchard_policy.epoch) &&
        a->priv[0]->media_connected==MTRUE && a->priv[0]->port_open==MTRUE &&
        a->priv[0]->curr_bss_params.bss_descriptor.channel==a->orchard_policy.channel &&
        !a->priv[1]->media_connected;
}

int orchard_visit_submit(t_void *adapter,const mlan_ioctl_req *r,t_u32 home,t_u64 issued_us)
{
    mlan_adapter *a=adapter;
    t_u64 now=0;
    if (!a || !r || !home || !r->pbuf || r->buf_len!=sizeof(mlan_ds_radio_cfg) ||
        !orchard_commands_drained(a,MTRUE) || !orchard_clock_now(a,&now) ||
        !issued_us || issued_us!=now/1000) return 0;
    const mlan_ds_radio_cfg *cfg=(const mlan_ds_radio_cfg *)r->pbuf;
    const mlan_ds_remain_chan *ch=&cfg->param.remain_chan;
    const unsigned remove=ch->remove;
    orchard_visit_wire *w=&a->orchard_policy.visit;
    if (remove>1 || r==&w->cell[0].request || r==&w->cell[1].request ||
        orchard_visit_phase(&w->cell[remove])!=ORCHARD_VISIT_EMPTY) return 0;
    orchard_visit_cell *cell=&w->cell[remove];
    if (remove) {
        if (r!=w->origin || r->pbuf!=w->body || w->home!=home || now<w->submitted[0] ||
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

int orchard_visit_drain(t_void *adapter,mlan_ioctl_req *r,t_u32 remove,t_u64 processed_us)
{
    mlan_adapter *a=adapter;
    if (!a || !r || remove>1) return ORCHARD_VISIT_REJECTED;
    orchard_visit_wire *w=&a->orchard_policy.visit;
    orchard_visit_cell *cell=&w->cell[remove];
    const t_u32 phase=orchard_visit_phase(cell);
    if (r!=w->origin || phase==ORCHARD_VISIT_EMPTY || phase==ORCHARD_VISIT_DRAINED)
        return ORCHARD_VISIT_REJECTED;
    if ((phase!=ORCHARD_VISIT_RETURNED && phase!=ORCHARD_VISIT_FAILED) ||
        !orchard_commands_drained(a,MTRUE)) return ORCHARD_VISIT_PENDING;
    t_u64 now=0;
    if (phase!=ORCHARD_VISIT_RETURNED || !orchard_clock_now(a,&now) ||
        now<w->submitted[remove] || now/1000!=processed_us ||
        !orchard_current(a,a->priv[1],a->orchard_policy.epoch) ||
        a->remain_on_channel!=(remove ? MFALSE : MTRUE) ||
        !orchard_visit_shape(w,r,w->body,remove,0) ||
        !orchard_visit_shape(w,&cell->request,(const t_u8 *)&cell->payload,remove,sizeof(cell->payload)) ||
        !orchard_visit_move(cell,ORCHARD_VISIT_RETURNED,ORCHARD_VISIT_DRAINED)) {
        __atomic_store_n(&cell->phase,ORCHARD_VISIT_FAILED,__ATOMIC_RELEASE);
        return ORCHARD_VISIT_REJECTED;
    }
    r->data_read_written=sizeof(cell->payload);
    return ORCHARD_VISIT_CONFIRMED;
}

int orchard_visit_home(t_void *adapter,t_u32 home,t_u64 delivered_us)
{
    mlan_adapter *a=adapter;
    t_u64 now=0;
    if (!a || !orchard_commands_drained(a,MTRUE) || !orchard_clock_now(a,&now) ||
        delivered_us!=now/1000) return 0;
    const orchard_policy_query *q=&a->orchard_policy;
    return q->visit.home==home && q->channel==home &&
        orchard_visit_phase(&q->visit.cell[1])==ORCHARD_VISIT_DRAINED &&
        orchard_policy_current(q,a);
}
