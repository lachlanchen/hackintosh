// SPDX-License-Identifier: GPL-2.0-only
/* Execute the transport at the actual MLAN drain point. Only the register
 * sink, clock, plan, bounded receipts and firmware replies are synthetic. */
#include "peer_visit_measure.inc"
static void *visitor;
static unsigned busy;
extern int visit_turn(void *,void *,t_u64);
extern void visit_queues(void);
int orchard_visit_poll(void *a)
{
    assert(a==&adapter && adapter.mlan_processing && !locked);
    if (!visitor) return 0;
    switch (busy) {
        case 0: break;
        case 11: adapter.data_sent=MTRUE; break;
        case 12: card.txbd_pending=1; break;
        case 13: card.rx_pending=1; break;
        case 14: adapter.bypass_pkt_count.value=1; break;
        case 15: station.wmm.tx_pkts_queued.value=1; break;
        case 16: adapter.priv[1]->wmm.tx_pkts_queued.value=1; break;
        default: assert(0);
    }
    int result=visit_turn(visitor,a,now/1000);
    if (busy) {
        adapter.data_sent=MFALSE;
        card.txbd_pending=card.rx_pending=0;
        adapter.bypass_pkt_count.value=station.wmm.tx_pkts_queued.value=0;
        adapter.priv[1]->wmm.tx_pkts_queued.value=0;
        busy=0;
    }
    return result;
}

void visit_start(void *owner,unsigned shared,unsigned enabled)
{
    visitor=NULL;
    policy_start(shared);
    policy_queue(enabled);
    assert(!adapter.remain_on_channel && !adapter.curr_cmd && !locked && writes==8);
    util_scalar_init(&adapter,&adapter.bypass_pkt_count,0,&locked,NULL);
    for (unsigned i=0;i<2;++i)
        util_scalar_init(&adapter,&adapter.priv[i]->wmm.tx_pkts_queued,0,&locked,NULL);
    adapter.data_sent=MFALSE;
    visitor=owner;
}

void visit_time(unsigned ns,unsigned stall_us)
{
    assert(visitor && !dispatch_stall);
    sample_clock_moves=ns;
    dispatch_stall=stall_us;
}

void visit_step(unsigned us,unsigned fault)
{
    now+=(t_u64)us*1000;
    switch (fault) {
        case 0: break;
        case 1: adapter.scan_processing=MTRUE; break;
        case 2: orchard_association_changed(&station); break;
        case 3: adapter.priv[1]->curr_addr[3]^=1; break;
        case 4: station.curr_bss_params.bss_descriptor.channel=40; break;
        case 5: adapter.orchard_policy.witness=ORCHARD_POLICY_OFF; break;
        case 6: adapter.fw_cap_info=0; break;
        case 7: orchard_secondary_cancel(&startup); break;
        case 8: station.port_open=MFALSE; break;
        case 9: adapter.orchard_policy.request.data_read_written=0; break;
        case 10: station.media_connected=MFALSE; orchard_association_changed(&station); break;
        case 17: dispatch_traffic=1; break;
        default: assert(fault>=11 && fault<=16); busy=fault; break;
    }
    assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS);
    assert(!adapter.mlan_processing && !locked && !dispatch_stall);
    assert(!adapter.dbg.num_cmd_host_to_card_failure);
    if (fault==17) {
        assert(!dispatch_traffic && card.txbd_pending==1);
        card.txbd_pending=0;
    }
}

void visit_check(unsigned pending,unsigned active)
{
    assert(!locked && !adapter.mlan_processing && !adapter.cmd_resp_received);
    assert(mapped==pending && timer==pending && writes==(pending ? 6 : 8));
    assert(adapter.curr_cmd==(pending ? &node : NULL) && card.cmdrsp_buf==&rx);
    assert(adapter.remain_on_channel==active);
    if (!pending) assert(!node.pioctl_buf && !node.respbuf);
}

/* Use the real level-triggered PCIe event and STA handler. An expiry
 * yields a flush and two notifications, not two independent visits. */
static _Alignas(mlan_event) t_u8 expiry_buffer[MAX_EVENT_SIZE+sizeof(mlan_event)];
static unsigned expiry_stage;
static mlan_status expiry_alloc(t_void *c,t_u32 n,t_u32 flags,t_u8 **buf)
{
    assert(c==&adapter && !locked && n==sizeof(expiry_buffer) && flags==MLAN_MEM_DEF);
    assert(expiry_stage==1 && adapter.orchard_policy.visit.expired);
    *buf=expiry_buffer;
    ++expiry_stage;
    return MLAN_STATUS_SUCCESS;
}
static mlan_status expiry_notify(t_void *c,pmlan_event event)
{
    assert(c==&adapter && !locked && expiry_stage>=2 && expiry_stage<=4);
    assert(event->bss_index==event_slot.bss_index && !adapter.remain_on_channel);
    assert(event->event_id==(expiry_stage==2 ? MLAN_EVENT_ID_DRV_FLUSH_RX_WORK :
                                              MLAN_EVENT_ID_FW_REMAIN_ON_CHAN_EXPIRED));
    assert(event->event_len==(expiry_stage==4 ? sizeof(remain_on_channel_info) : 0));
    ++expiry_stage;
    return MLAN_STATUS_SUCCESS;
}
static mlan_status expiry_free(t_void *c,t_u8 *buf)
{
    assert(c==&adapter && !locked && buf==expiry_buffer && expiry_stage==5);
    ++expiry_stage;
    return MLAN_STATUS_SUCCESS;
}
static mlan_status expiry_receive(t_void *c,t_u8 *p,t_u64 token,t_u32 len,t_u32 dir)
{
    assert(c==&adapter && !locked && token==3 && p==event_memory+1 && len==MAX_EVENT_SIZE);
    assert(dir==PCI_DMA_FROMDEVICE && !expiry_stage);
    ++expiry_stage;
    return MLAN_STATUS_SUCCESS;
}
static mlan_status expiry_done(mlan_adapter *a,mlan_buffer *b,mlan_status s)
{
    assert(a==&adapter && b==&event_slot && s==MLAN_STATUS_SUCCESS && expiry_stage==6 && !locked);
    a->pmlan_buffer_event=NULL;
    a->event_received=MFALSE;
    a->event_cause=0;
    ++expiry_stage;
    return MLAN_STATUS_SUCCESS;
}
void visit_expire(unsigned sender)
{
    assert(sender<2 && visitor && !locked && !adapter.mlan_processing && !expiry_stage);
    const int dma=mapped, armed=timer, before=completions, written=writes;
    mlan_pcie_evt_buf desc={0};
    event_slot=(mlan_buffer){.pbuf=event_memory,.total_pcie_buf_len=sizeof(event_memory),
        .buf_pa=3,.data_offset=1,.data_len=MAX_EVENT_SIZE};
    const t_u8 event[]={10,0,MLAN_TYPE_EVENT,0,EVENT_REMAIN_ON_CHANNEL_EXPIRED,0,0,sender*2,0,0};
    __builtin_memcpy(event_memory+1,event,sizeof(event));
    card.evtbd_ring[0]=(t_u8 *)&desc;
    card.evt_buf_list[0]=&event_slot;
    adapter.pmlan_event_lock=&locked;
    adapter.callbacks.moal_read_reg=map_read;
    adapter.callbacks.orchard_receive=expiry_receive;
    adapter.callbacks.moal_malloc=expiry_alloc;
    adapter.callbacks.moal_mfree=expiry_free;
    adapter.callbacks.moal_recv_event=expiry_notify;
    adapter.ops.event_complete=expiry_done;
    adapter.priv[sender]->ops.process_event=wlan_ops_sta_process_event;
    adapter.mlan_processing=MTRUE;
    assert(wlan_pcie_process_event_ready(&adapter)==MLAN_STATUS_SUCCESS);
    assert(!card.evt_buf_list[0] && adapter.event_received && expiry_stage==1);
    assert(wlan_process_event(&adapter)==MLAN_STATUS_SUCCESS && expiry_stage==7);
    assert(!adapter.remain_on_channel && event_slot.bss_index==sender && !adapter.event_received);
    assert(!locked && mapped==dma && timer==armed && completions==before && writes==written);
    card.evtbd_ring[0]=NULL;
    adapter.mlan_processing=MFALSE;
    expiry_stage=0;
}

void visit_answer(unsigned remove,unsigned ch,unsigned ms,unsigned us,unsigned fault)
{
    visit_check(1,remove && !adapter.orchard_policy.visit.expired);
    const int count=completions;
    orchard_visit_wire *w=&adapter.orchard_policy.visit;
    mlan_ioctl_req *r=&w->cell[remove].request;
    assert(node.priv==adapter.priv[1] && node.pioctl_buf==r && w->origin!=r);
    assert(w->submitted[remove] && w->submitted[remove]<=w->dispatched[remove]);
    assert(w->dispatched[remove]<=now && w->dispatched[remove]/1000<w->limit_us[remove]);
    assert(w->channel==ch && w->home==TestStationHome && w->period==ms && r->reserved_1==w->token);
    assert(!orchard_visit_return(&adapter,w->origin,MLAN_STATUS_SUCCESS));
    mlan_ioctl_req copy=*r;
    assert(!orchard_visit_return(&adapter,&copy,MLAN_STATUS_SUCCESS));
    if (remove) {
        assert(orchard_visit_return(&adapter,&w->cell[0].request,MLAN_STATUS_FAILURE));
        assert(w->cell[0].phase==ORCHARD_VISIT_DRAINED);
    }
    const unsigned bytes=sizeof(HostCmd_DS_REMAIN_ON_CHANNEL)+S_DS_GEN+PCIE_INTF_HEADER_LEN;
    assert(tx.data_len==bytes && load16(out)==bytes && load16(out+2)==MLAN_TYPE_CMD);
    assert(load16(out+4)==HostCmd_CMD_802_11_REMAIN_ON_CHANNEL && load16(out+6)==bytes-4);
    assert(HostCmd_GET_BSS_TYPE(load16(out+8))==MLAN_BSS_TYPE_WIFIDIRECT);
    assert(!HostCmd_GET_BSS_NO(load16(out+8)) && !load16(out+10));
    assert(load16(out+12)==(remove ? HostCmd_ACT_GEN_REMOVE : HostCmd_ACT_GEN_SET));
    const HostCmd_DS_REMAIN_ON_CHANNEL *sent=(const HostCmd_DS_REMAIN_ON_CHANNEL *)(out+12);
    assert(sent->channel==(remove ? 0 : ch) && sent->remain_period==(remove ? 0 : ms));
    assert(!sent->reserved && !sent->status);
    __builtin_memcpy(in,out,bytes);
    store16(in+4,HostCmd_RET_BIT|HostCmd_CMD_802_11_REMAIN_ON_CHANNEL);
    HostCmd_DS_REMAIN_ON_CHANNEL *echo=(HostCmd_DS_REMAIN_ON_CHANNEL *)(in+12);
    switch (fault) {
        case 0: break;
        case 1: echo->channel^=1; break;
        case 2: echo->remain_period^=1; break;
        case 3: echo->status=1; break;
        case 4: echo->reserved=1; break;
        case 5: store16(in+12,HostCmd_ACT_GEN_GET); break;
        case 6: store16(in,bytes-1); break;
        case 7: in[8]^=1; break;
        case 8: store16(in+10,1); break;
        case 9: node.cmd_flag|=CMD_F_CANCELED; break;
        case 10: r->reserved_1++; break;
        case 11: w->cell[remove].payload.param.remain_chan.channel^=1; break;
        case 12: orchard_association_changed(&station); break;
        case 13: adapter.scan_processing=MTRUE; break;
        case 14: orchard_retire(adapter.priv[1]); break;
        default: assert(0);
    }
    now+=(t_u64)us*1000;
    adapter.cmd_sent=MFALSE;
    mlan_process_pcie_interrupt_cb(&adapter,RX_CMD_RESP);
    assert(!adapter.mlan_processing && !locked && completions==count+1);
    assert(!adapter.cmd_resp_received && !adapter.data_sent);
}

void visit_end(unsigned active)
{
    visit_check(0,active);
    visit_time(0,0);
    visitor=NULL;
}
