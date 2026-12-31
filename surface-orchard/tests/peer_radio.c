// SPDX-License-Identifier: GPL-2.0-only
// Exercise the actual station IOCTL and PCIe queues. No card, physical
// addresses, interrupts, or access to the host's network interfaces.
#include <assert.h>
#include <stdio.h>
#include "mlan.h"
#include "mlan_join.h"
#include "mlan_util.h"
#include "mlan_fw.h"
#include "mlan_main.h"
#ifdef ORCHARD_STATION_TIMEBASE
#include "StationClock.h"
#include "PeerCommand.h"
#else
#include "PeerArrival.h"
#include "PeerIdentity.h"
#include "PeerSecondary.h"
#include "PeerTransmit.h"
#include "PeerAnswer.h"
#endif
#include "mlan_pcie.c"
#ifdef ORCHARD_PEER_FUSION
#include "peer_clock_owner.inc"
#endif

static mlan_adapter adapter;
static mlan_private station;
static mlan_pcie_card card;
static cmd_ctrl_node node;
static mlan_buffer tx, rx;
static t_u8 out[WLAN_UPLD_SIZE], in[WLAN_UPLD_SIZE];
static t_u64 now;
static int locked, mapped, timer, writes, completions;
#if defined(ORCHARD_POLICY_QUEUE) && defined(ORCHARD_CHANNEL_MAP)
static unsigned sample_clock_moves;
#ifdef ORCHARD_VISIT_REHEARSAL
static unsigned dispatch_stall, dispatch_traffic;
#endif
#endif
#ifdef ORCHARD_STATION_TIMEBASE
static orchard_tsf_trial clock_trial;
static t_u32 clock_generation;
static int responses;
#else
static int dispatch;
static orchard_clock_io *pending;
static orchard_clock_io overlap;
static orchard_clock_pair *pair;
static orchard_identity *readback;
static orchard_probe *probe;
static orchard_secondary *secondary;
#ifdef ORCHARD_STATION_RING
static orchard_probe *timed;
static orchard_action_io *filtering;
static int advance_clock;
#endif
#endif
static mlan_status locked_callback(t_void *context,t_void *lock)
{
    assert(context==&adapter && lock==&locked && !locked);
    locked=1;
    return MLAN_STATUS_SUCCESS;
}
static mlan_status unlocked_callback(t_void *context,t_void *lock)
{
    assert(context==&adapter && lock==&locked && locked);
    locked=0;
    return MLAN_STATUS_SUCCESS;
}
static mlan_status start_timer(t_void *c,t_void *t,t_u8 periodic,t_u32 ms)
{
    assert(c==&adapter && t==&timer && !periodic && ms && !timer);
    timer=1;
    return MLAN_STATUS_SUCCESS;
}
static mlan_status stop_timer(t_void *c,t_void *t)
{
    assert(c==&adapter && t==&timer && timer);
    timer=0;
    return MLAN_STATUS_SUCCESS;
}
static mlan_status continuous(t_void *c,t_u64 *stamp)
{
    assert(c==&adapter);
#ifdef ORCHARD_STATION_TIMEBASE
    *stamp=++now;
#elif defined(ORCHARD_POLICY_QUEUE) && defined(ORCHARD_CHANNEL_MAP)
#ifdef ORCHARD_VISIT_REHEARSAL
    if ((dispatch_stall || dispatch_traffic) && adapter.curr_cmd==&node && !mapped &&
        !tx.data_offset && adapter.orchard_policy.visit.origin) {
        now+=(t_u64)dispatch_stall*1000;
        dispatch_stall=0;
        if (dispatch_traffic) {
            card.txbd_pending=1;
            dispatch_traffic=0;
        }
    }
#endif
    now+=sample_clock_moves;
    *stamp=now;
#elif defined(ORCHARD_STATION_RING)
    *stamp=advance_clock ? ++now : now;
#else
    *stamp=now;
#endif
    return MLAN_STATUS_SUCCESS;
}
static mlan_status wall(t_void *c,t_u32 *sec,t_u32 *us)
{
    assert(c==&adapter);
    *sec=now/1000000000;
    *us=now/1000%1000000;
    return MLAN_STATUS_SUCCESS;
}
static t_void *fill(t_void *c,t_void *p,t_u8 value,t_u32 bytes)
{
    assert(c==&adapter);
    return __builtin_memset(p,value,bytes);
}
static t_void *copy_bytes(t_void *c,t_void *to,const t_void *from,t_u32 n)
{
    assert(c==&adapter);
    return __builtin_memcpy(to,from,n);
}
static t_void *copy_bounded(t_void *c,t_void *to,const t_void *from,t_u32 n,t_u32 size)
{
    assert(n<=size);
    return copy_bytes(c,to,from,n);
}
static t_u16 load16(const void *p)
{
    return orchard_read16(p);
}
static t_u32 load32(const void *p)
{
    t_u32 v;
    __builtin_memcpy(&v,p,sizeof(v));
    return v;
}
static void store16(void *p,t_u16 v)
{
    __builtin_memcpy(p,&v,2);
}
static mlan_status map_cmd(t_void *c,t_u8 *p,t_u64 *token,t_u32 size,t_u32 direction)
{
    assert(c==&adapter && p==out && !mapped && size==WLAN_UPLD_SIZE && direction==PCI_DMA_TODEVICE);
    mapped=1;
    *token=1;
    return MLAN_STATUS_SUCCESS;
}
static mlan_status unmap_cmd(t_void *c,t_u8 *p,t_u64 token,t_u32 size,t_u32 direction)
{
    assert(c==&adapter && p==out && mapped && token==1 && size==WLAN_UPLD_SIZE && direction==PCI_DMA_TODEVICE);
    mapped=0;
    return MLAN_STATUS_SUCCESS;
}
static mlan_status register_sink(t_void *c,t_u32 reg,t_u32 value)
{
#ifdef ORCHARD_STATION_TIMEBASE
    if (writes==8) {
        assert(responses==1 && completions==1 && !locked && mapped && card.cmdrsp_buf==&rx);
        writes=0;
    }
#endif
#ifdef ORCHARD_HOST_MAILBOX
#ifdef ORCHARD_VISIT_REHEARSAL
    if (writes==8 && adapter.curr_cmd && adapter.orchard_policy.visit.origin) {
        const orchard_visit_wire *w=&adapter.orchard_policy.visit;
        const orchard_visit_cell *cell=&w->cell[adapter.remain_on_channel!=0];
        assert(adapter.mlan_processing && mapped && card.cmdrsp_buf==&rx);
        assert(adapter.curr_cmd->pioctl_buf==&cell->request && cell->phase==ORCHARD_VISIT_SENT);
        const orchard_secondary *owner=adapter.orchard_secondary_owner;
        assert(owner && owner->owner==&adapter && owner->completed && owner->finished);
        writes=0;
    }
#endif
#if defined(ORCHARD_POLICY_QUEUE) && defined(ORCHARD_CHANNEL_MAP)
    if (writes==8 && sample_clock_moves && adapter.orchard_policy.measure) {
        const orchard_tsf_trial *sample=&adapter.orchard_policy.sample;
        unsigned index=orchard_tsf_phase(sample)==ORCHARD_TSF_SECOND;
        assert(mapped && adapter.mlan_processing && card.cmdrsp_buf==&rx && !secondary);
        assert(adapter.curr_cmd==&node && node.pioctl_buf==&sample->io[index].request);
        assert(!locked && load16(out+4)==HostCmd_CMD_GET_TSF);
        writes=0;
    }
#endif
    if (writes==8 && adapter.orchard_secondary_owner && !adapter.orchard_probe_slot) {
        assert(mapped && adapter.mlan_processing && card.cmdrsp_buf==&rx);
        assert(secondary && adapter.orchard_secondary_owner==secondary && secondary->completed);
        writes=0;
    }
    if (writes==8 && adapter.orchard_probe_slot) {
        assert(mapped && adapter.mlan_processing && card.cmdrsp_buf==&rx);
#ifdef ORCHARD_STATION_RING
        if (filtering) {
            assert(!probe && !readback && !locked && !timed && filtering->step<OrchardActionSteps);
            assert(filtering->phase==orchard_action_state(filtering->step,OrchardActionSent));
        } else if (timed && timed->watch.state==OrchardWatchReading) {
            assert(!locked && !probe && adapter.orchard_probe_slot==timed);
            assert(!timed->prediction.clock_active && !timed->publication.state);
            assert(!adapter.orchard_aw.local.revision && !adapter.orchard_aw.remote.slot.start_ns);
            assert(timed->watch.reads.completed+1==timed->watch.reads.issued);
        } else if (timed) {
            assert(!probe && !readback && !locked && adapter.orchard_probe_slot==timed);
            const orchard_prediction *s=&timed->prediction;
            if (s->clock_active) assert(s->calibration.issued==2 &&
                (s->clock_active==2 || (s->clock_active==8 && s->local.clocks.issued==2) ||
                 (s->clock_active==10 && timed->watch.clocks.issued==2)));
            else {
                assert(s->target.phase==OrchardPredictClosing && s->anchors[1].consumed);
                assert(s->filter.phase==orchard_action_state(OrchardActionRemove,OrchardActionSent));
            }
        } else
#endif
        assert(probe && adapter.orchard_probe_slot==probe && readback->completed);
        writes=0;
    }
#endif
    assert(c==&adapter && writes<8);
    const t_u32 order[8]={REG_CMDRSP_ADDR_LO,REG_CMDRSP_ADDR_HI,card.reg->reg_scratch_0,
                         card.reg->reg_scratch_1,card.reg->reg_scratch_2,card.reg->reg_cpu_int_event,
                         REG_CMDRSP_ADDR_LO,REG_CMDRSP_ADDR_HI};
    assert(order[writes]==reg);
    if (writes>=6) assert(!mapped && !value);
    else assert(mapped);
    writes++;
    return MLAN_STATUS_SUCCESS;
}
static mlan_status completed(t_void *c,pmlan_ioctl_req r,mlan_status status)
{
    assert(c==&adapter && locked && !mapped && !timer);
#ifdef ORCHARD_VISIT_REHEARSAL
    if (orchard_visit_return(c,r,status)) {
        const unsigned step=r==&adapter.orchard_policy.visit.cell[1].request;
        assert(r==&adapter.orchard_policy.visit.cell[step].request);
        const unsigned phase=adapter.orchard_policy.visit.cell[step].phase;
        assert(phase==ORCHARD_VISIT_RETURNED || phase==ORCHARD_VISIT_FAILED);
        if (card.cmdrsp_buf) {
            assert(status==MLAN_STATUS_FAILURE && r->status_code==MLAN_ERROR_CMD_CANCEL);
            assert(phase==ORCHARD_VISIT_FAILED && card.cmdrsp_buf==&rx && writes==8);
            assert(!adapter.orchard_policy.visit.dispatched[step] && !adapter.cmd_sent);
        }
        assert(orchard_visit_return(c,r,MLAN_STATUS_FAILURE));
        assert(adapter.orchard_policy.visit.cell[step].phase==phase);
        ++completions;
        return MLAN_STATUS_SUCCESS;
    }
#endif
    assert(!card.cmdrsp_buf);
#ifdef ORCHARD_POLICY_QUEUE
#ifdef ORCHARD_CHANNEL_MAP
    orchard_tsf_trial *measurement=&adapter.orchard_policy.sample;
    if (r==&measurement->io[0].request || r==&measurement->io[1].request) {
        assert(orchard_host_policy_return(c,r,status));
        const unsigned phase=orchard_tsf_phase(measurement);
        assert(phase==ORCHARD_TSF_DONE1 || phase==ORCHARD_TSF_DONE2 || phase==ORCHARD_TSF_FAILED);
        assert(orchard_host_policy_return(c,r,MLAN_STATUS_FAILURE));
        assert(phase==orchard_tsf_phase(measurement));
        ++completions;
        return MLAN_STATUS_SUCCESS;
    }
#endif
    if (orchard_host_policy_return(c,r,status)) {
        assert(r==&adapter.orchard_policy.request);
        unsigned phase=orchard_host_policy_phase(c);
        assert(phase==ORCHARD_POLICY_RETURNED || phase==ORCHARD_POLICY_REFUSED);
        assert(orchard_host_policy_return(c,r,MLAN_STATUS_FAILURE));
        assert(orchard_host_policy_phase(c)==phase);
        ++completions;
        return MLAN_STATUS_SUCCESS;
    }
#endif
#ifdef ORCHARD_STATION_TIMEBASE
    assert(r==&clock_trial.io[completions].request && completions<2);
    assert(orchard_tsf_complete(&clock_trial,r,status,clock_generation,++now));
    t_u32 phase=orchard_tsf_phase(&clock_trial);
    assert(orchard_tsf_complete(&clock_trial,r,status,clock_generation,++now));
    assert(orchard_tsf_phase(&clock_trial)==phase);
#else
#ifdef ORCHARD_STATION_RING
    if (timed && readback) {
        assert(readback==&timed->watch.reads && !probe && !pending && !pair && !secondary);
        assert(orchard_mailbox_complete(&timed->box,&adapter,r,status)==ORCHARD_FOREIGN);
        assert(orchard_host_clock_return(timed,&adapter,r,MLAN_STATUS_PENDING)==ORCHARD_STALE);
        assert(orchard_host_clock_return(timed,&adapter,r,status)==ORCHARD_DELIVERED);
        assert(orchard_host_clock_return(timed,&adapter,r,status)==ORCHARD_STALE);
        return MLAN_STATUS_SUCCESS;
    }
    if (timed) {
        assert(!probe && !readback && !pending && !pair && !secondary);
        orchard_prediction *s=&timed->prediction;
        const unsigned slot=s->clock_active;
#ifdef ORCHARD_PEER_LATCH
        if (slot>=OrchardLatchBase) {
            const unsigned n=slot-OrchardLatchBase;
            assert(s->measure && n<OrchardLatchCount && r==&s->edges[n].request);
            assert(orchard_host_clock_return(timed,&adapter,&overlap.request,status)==ORCHARD_FOREIGN);
            assert(orchard_host_clock_return(timed,NULL,r,status)==ORCHARD_STALE);
            assert(orchard_host_clock_return(timed,&card,r,status)==ORCHARD_STALE);
            assert(orchard_host_clock_return(timed,&adapter,&s->edges[n^1].request,status)==ORCHARD_STALE);
            assert(orchard_host_clock_return(timed,&adapter,r,MLAN_STATUS_PENDING)==ORCHARD_STALE);
            assert(s->clock_active==slot);
            assert(orchard_host_clock_return(timed,&adapter,r,status)==ORCHARD_DELIVERED);
            assert(orchard_host_clock_return(timed,&adapter,r,status)==ORCHARD_STALE);
            assert(!s->clock_active);
            ++completions;
            return MLAN_STATUS_SUCCESS;
        }
#endif
        assert(slot>=1 && slot<=10);
        orchard_clock_pair *clocks=slot>=9 ? &timed->watch.clocks : slot>=7 ? &s->local.clocks :
            slot<=2 ? &s->calibration : &s->anchors[(slot-3)/2];
        const unsigned n=clocks->issued;
        assert(n==1+(slot-1)%2 && r==&clocks->io[n-1].request);
        assert(orchard_host_clock_return(timed,&adapter,&overlap.request,status)==ORCHARD_FOREIGN);
        assert(orchard_host_clock_return(timed,NULL,r,status)==ORCHARD_STALE);
        assert(orchard_host_clock_return(timed,&card,r,status)==ORCHARD_STALE);
        for (unsigned i=0;i<10;++i) {
            orchard_clock_pair *other=i>=8 ? &timed->watch.clocks : i>=6 ? &s->local.clocks :
                i<2 ? &s->calibration : &s->anchors[i/2-1];
            if (i+1!=slot)
                assert(orchard_host_clock_return(timed,&adapter,&other->io[i%2].request,status)==ORCHARD_STALE);
        }
        assert(orchard_host_clock_return(timed,&adapter,r,MLAN_STATUS_PENDING)==ORCHARD_STALE);
        assert(s->clock_active==slot && clocks->io[n-1].sample.request==r);
        assert(orchard_host_clock_return(timed,&adapter,r,status)==ORCHARD_DELIVERED);
        assert(orchard_host_clock_return(timed,&adapter,r,status)==ORCHARD_STALE);
        assert(clocks->issued==n && !s->clock_active && !clocks->io[n-1].sample.request);
        ++completions;
        return MLAN_STATUS_SUCCESS;
    }
#endif
    if (secondary) {
        assert(!readback && !pending && !probe && !pair);
#ifdef ORCHARD_HOST_MAILBOX
        if (dispatch==2) {
            assert(!orchard_host_secondary_return(secondary,&adapter,&overlap.request,status));
            assert(orchard_host_secondary_return(secondary,NULL,r,status));
            assert(orchard_host_secondary_return(secondary,&adapter,r,MLAN_STATUS_PENDING));
            assert(secondary->active && secondary->completed+1==secondary->issued);
            assert(orchard_host_secondary_return(secondary,&adapter,r,status));
            assert(orchard_host_secondary_return(secondary,&adapter,r,status));
            assert(!secondary->active && secondary->completed==secondary->issued);
            return MLAN_STATUS_SUCCESS;
        }
#endif
        assert(!orchard_secondary_complete(secondary,NULL,r,status));
        assert(!orchard_secondary_complete(secondary,&adapter,r,MLAN_STATUS_PENDING));
        assert(!orchard_secondary_complete(secondary,&adapter,&overlap.request,status));
        assert(orchard_secondary_complete(secondary,&adapter,r,status));
        assert(!orchard_secondary_complete(secondary,&adapter,r,status));
        return MLAN_STATUS_SUCCESS;
    }
    if (readback) {
        assert(!pending && !pair && !orchard_clock_idle(&adapter));
        if (probe) {
            orchard_mailbox *box=&probe->box;
            assert(orchard_mailbox_complete(box,&adapter,&overlap.request,status)==ORCHARD_FOREIGN);
            assert(orchard_mailbox_complete(box,&adapter,r,MLAN_STATUS_PENDING)==ORCHARD_STALE);
            assert(orchard_mailbox_complete(box,&adapter,r,status)==ORCHARD_DELIVERED);
            assert(orchard_mailbox_complete(box,&adapter,r,status)==ORCHARD_STALE);
            return MLAN_STATUS_SUCCESS;
        }
        assert(!orchard_identity_completed(readback,&adapter,r,MLAN_STATUS_PENDING));
        assert(orchard_identity_completed(readback,&adapter,r,status));
        assert(!orchard_identity_completed(readback,&adapter,r,status));
        return MLAN_STATUS_SUCCESS;
    }
    assert(pending);
    if (pair) {
        assert(orchard_pair_completed(pair,&station,r,status));
        assert(!orchard_pair_completed(pair,&station,r,status));
        assert(!orchard_clock_idle(&adapter));
    } else assert(orchard_clock_completed(&station,pending,r,status));
    assert(!orchard_clock_completed(&station,pending,r,status));
    assert(!orchard_clock_issue(&station,&overlap,7) && !overlap.sample.before_ns);
    assert(!pending->sample.request);
#endif
    ++completions;
    return MLAN_STATUS_SUCCESS;
}
static void init(void)
{
    mlan_drvdbg=0;
    mlan_adapter *a=&adapter;
    a->priv[0]=&station;
    a->priv_num=1;
    a->pmoal_handle=a;
    a->pmlan_cmd_lock=&locked;
    a->pmain_proc_lock=&locked;
    util_scalar_init(a,&a->rx_refill_start_index,MLAN_INVALID_TXRX_INDEX_VAL,&locked,NULL);
    a->pmlan_cmd_timer=&timer;
    a->pcard_pcie=&card;
    a->card_type=CARD_TYPE_PCIE8897;
    a->pcard_info=&mlan_card_info_pcie8897;
    a->ops=mlan_pcie_ops;
    a->radio_on=MTRUE;
    a->ps_state=PS_STATE_AWAKE;
    a->hw_status=WlanHardwareStatusReady;
    mlan_callbacks *cb=&a->callbacks;
#ifdef ORCHARD_PEER_FUSION
    clock_callbacks(cb);
#endif
    cb->moal_spin_lock=locked_callback;
    cb->moal_spin_unlock=unlocked_callback;
    cb->moal_start_timer=start_timer;
    cb->moal_stop_timer=stop_timer;
    cb->moal_get_system_time=wall;
    cb->moal_get_boot_ktime=continuous;
    cb->moal_memset=fill;
    cb->moal_memcpy=copy_bytes;
    cb->moal_memcpy_ext=copy_bounded;
    cb->moal_unaligned_access.moal_read_u16=load16;
    cb->moal_unaligned_access.moal_read_u32=load32;
    cb->moal_unaligned_access.moal_write_u16=store16;
    cb->moal_map_memory=map_cmd;
    cb->moal_unmap_memory=unmap_cmd;
    cb->moal_write_reg=register_sink;
    cb->moal_ioctl_complete=completed;
    card.reg=&mlan_reg_pcie8897;
    card.cmdrsp_buf=&rx;
    tx.pbuf=out;
    rx.pbuf=in;
    rx.buf_pa=2;
    rx.total_pcie_buf_len=sizeof(in);
    node.pmbuf=&tx;
    util_init_list_head(a,&a->cmd_free_q,MFALSE,NULL);
    util_init_list_head(a,&a->cmd_pending_q,MFALSE,NULL);
    util_enqueue_list_tail(a,&a->cmd_free_q,(pmlan_linked_list)&node,NULL,NULL);
    station=(mlan_private){.adapter=a,.bss_type=MLAN_BSS_TYPE_STA,.bss_role=MLAN_BSS_ROLE_STA,
        .media_connected=MTRUE,.bss_mode=MLAN_BSS_MODE_INFRA,.frame_type=MLAN_DATA_FRAME_TYPE_ETH_II,
        .port_open=MTRUE,.curr_addr={2,1,2,3,4,5}};
    station.curr_bss_params.bss_descriptor.channel=44;
    station.curr_bss_params.bss_descriptor.mac_address[0]=2;
    station.ops.ioctl=wlan_ops_sta_ioctl;
    station.ops.prepare_cmd=wlan_ops_sta_prepare_cmd;
    station.ops.process_cmdresp=wlan_ops_sta_process_cmdresp;
#ifndef ORCHARD_STATION_TIMEBASE
    assert(orchard_publish(&station));
    orchard_association_changed(&station);
#endif
}

#ifdef ORCHARD_STATION_TIMEBASE
#include "station_clock.inc"
#else
enum fault {Valid, Tag, Short, Failed, Late, Rejoin, Scan, Cancel, Invalid};

static void clock_response(t_u64 tsf,enum fault fault)
{
    assert(tx.data_len==20 && load16(out)==20 && load16(out+2)==MLAN_TYPE_CMD &&
           load16(out+4)==HostCmd_CMD_GET_TSF && load16(out+6)==16);
    __builtin_memcpy(in,out,20);
    store16(in+4,HostCmd_RET_BIT|HostCmd_CMD_GET_TSF);
    __builtin_memcpy(in+12,&tsf,sizeof(tsf));
    now+=100000;
    switch (fault) {
    case Valid: break;
    case Tag: in[8]^=1; break;
    case Short: store16(in,19); break;
    case Failed: store16(in+10,1); break;
    case Late: now+=1000000; break;
    case Rejoin: orchard_association_changed(&station); break;
    case Scan: adapter.scan_processing=MTRUE; break;
    case Cancel: node.cmd_flag|=CMD_F_CANCELED; break;
    case Invalid: __builtin_memset(in+12,0,8); break;
    }
}

static void exchange(orchard_clock_io *op,t_ptr id,t_u64 tsf,enum fault fault)
{
    writes=0;
    pending=op;
    int before=completions;
    if (pair) {
        assert(orchard_pair_step(pair,&station,id)==ORCHARD_PAIR_SUBMITTED);
        assert(op==&pair->io[pair->issued-1]);
        assert(orchard_pair_step(pair,&station,id)==ORCHARD_PAIR_WAIT);
    } else assert(orchard_clock_issue(&station,op,id));
    assert(!orchard_clock_issue(&station,op,id+1));
    assert(!locked && op->sample.request && !adapter.curr_cmd && !mapped);
    assert(!orchard_clock_issue(&station,&overlap,7) && !overlap.sample.before_ns);
    if (dispatch) {
        // A station data transfer may still be in flight. The command
        // processor can run without taking ownership of the TX queue.
        adapter.data_sent=MTRUE;
        assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS);
        assert(!adapter.mlan_processing);
    } else assert(wlan_exec_next_cmd(&adapter)==MLAN_STATUS_SUCCESS);
    assert(writes==6 && !locked && mapped && timer && adapter.curr_cmd==&node);
    if (pair) assert(orchard_pair_step(pair,&station,id)==ORCHARD_PAIR_WAIT);
    assert(!orchard_clock_issue(&station,&overlap,7) && !overlap.sample.before_ns);
    clock_response(tsf,fault);
    if (pair && (fault==Late || fault==Rejoin || fault==Scan)) {
        assert(orchard_pair_step(pair,&station,id)==ORCHARD_PAIR_WAIT && pair->discard);
        assert(pending->sample.request && mapped && timer);
    }
    adapter.cmd_sent=MFALSE;
    if (dispatch) {
        mlan_process_pcie_interrupt_cb(&adapter,RX_CMD_RESP);
        assert(!adapter.mlan_processing && !adapter.cmd_resp_received && writes==8 && adapter.data_sent);
        adapter.data_sent=MFALSE;
    } else {
        assert(wlan_pcie_process_cmd_resp(&adapter)==MLAN_STATUS_SUCCESS);
        assert(adapter.cmd_resp_received && writes==8 && !locked && !mapped && !card.cmdrsp_buf);
        assert(!orchard_clock_issue(&station,&overlap,7) && !overlap.sample.before_ns);
        adapter.cmd_resp_received=MFALSE;
        mlan_status status=wlan_process_cmdresp(&adapter);
        assert(status==((fault==Valid || fault==Late) ? MLAN_STATUS_SUCCESS : MLAN_STATUS_FAILURE));
    }
    adapter.scan_processing=MFALSE;
    assert(!locked && !timer && completions==before+1 && !adapter.curr_cmd && card.cmdrsp_buf==&rx);
    assert(op->sample.tsf_us==(fault==Valid ? tsf : 0) && !orchard_clock_issue(&station,op,id+1));
    assert(!rx.data_offset && !node.respbuf && !node.pioctl_buf && !card.cmd_buf);
    pending=NULL;
}

static void pairs(void)
{
    static orchard_clock_pair store;
    pair=&store;
    int start=completions;
    orchard_home_slot slot;
    assert(orchard_pair_step(pair,&station,0)==ORCHARD_PAIR_RETIRED);
    assert(orchard_pair_step(pair,&station,(t_ptr)-1)==ORCHARD_PAIR_RETIRED);
#ifdef ORCHARD_HOME_36
    station.curr_bss_params.bss_descriptor.channel=48;
#else
    station.curr_bss_params.bss_descriptor.channel=36;
#endif
    assert(orchard_pair_step(pair,&station,5555)==ORCHARD_PAIR_RETIRED);
    station.curr_bss_params.bss_descriptor.channel=44;
    adapter.mlan_processing=MTRUE;
    assert(orchard_pair_step(pair,&station,5555)==ORCHARD_PAIR_WAIT && !pair->issued);
    adapter.mlan_processing=MFALSE;
    unsigned accepted=0;
    for (unsigned i=0;i<1024;++i) {
        __builtin_memset(pair,0,sizeof(*pair));
        dispatch=i>=512;
        const unsigned problem=i%32;
        const t_ptr token=6000+2*i;
        now+=2000000;
        const enum fault first=problem<=Invalid ? (enum fault)problem : Valid;
        exchange(&pair->io[0],token,now/1000,first);
        if (problem==9) orchard_pair_discard(pair);
        if (problem==10) orchard_association_changed(&station);
        if (problem==11) now+=65536001;
        if (first!=Valid || (problem>=9 && problem<=12)) {
            assert(orchard_pair_step(pair,&station,token+(problem==12))==ORCHARD_PAIR_RETIRED);
            assert(pair->issued==1 && !pair->io[1].sample.before_ns);
            continue;
        }
        assert(orchard_pair_step(pair,&station,token)==ORCHARD_PAIR_WAIT && pair->issued==1);
        now+=900000;
        const enum fault second=problem>12 && problem<=12+Invalid ? (enum fault)(problem-12) : Valid;
        const t_u64 tick=now/1000;
        exchange(&pair->io[1],token,tick+(problem==21 ? 9999 : 0),second);
        assert(!orchard_pair_completed(pair,&station,&pair->io[0].request,MLAN_STATUS_SUCCESS));
        if (problem==22) orchard_pair_discard(pair);
        if (problem==23) orchard_association_changed(&station);
        if (problem==24) now+=65536001;
        if (problem==25) adapter.scan_processing=MTRUE;
        if (problem==26) adapter.ps_state=PS_STATE_SLEEP;
        adapter.mlan_processing=MTRUE;
        assert(!orchard_pair_project(pair,&station,tick+1000,tick+17384,100,100000,&slot));
        adapter.mlan_processing=MFALSE;
        adapter.scan_processing=MFALSE;
        adapter.ps_state=PS_STATE_AWAKE;
        __builtin_memset(&slot,0,sizeof(slot));
        const int good=!problem || problem>=27;
        assert(orchard_pair_project(pair,&station,tick+1000,tick+17384,100,100000,&slot)==good);
        if (good) {
            ++accepted;
            assert(slot.channel==44 && slot.start_ns>now && slot.end_ns>slot.start_ns);
        } else assert(!slot.start_ns && !slot.end_ns);
        assert(!orchard_pair_project(pair,&station,tick+1000,tick+17384,100,100000,&slot));
        assert(orchard_pair_step(pair,&station,token)==ORCHARD_PAIR_RETIRED);
    }
    pair=NULL;
    assert(accepted==192 && completions-start==1664 && orchard_clock_idle(&adapter));
    puts("Passed: 1024 paired clock attempts; 1664 completions; 192 single-use projections.");
}

#include "peer_secondary.inc"
#include "peer_identity.inc"
#include "peer_arrival.inc"
#ifdef ORCHARD_PEER_EMBEDDED
#include "peer_embedded.inc"
#endif
#include "peer_symbol.inc"
#include "peer_cross_time.inc"
#include "peer_control.inc"
#include "peer_ingress.inc"
#ifdef ORCHARD_STATION_RING
#include "station_event.inc"
#endif
#include "peer_sync.inc"
#include "peer_answer.inc"
#include "peer_publish.inc"
#include "peer_phase.inc"
#ifdef ORCHARD_STATION_RING
#include "peer_prediction.inc"
#endif
#include "peer_timeline.inc"

static void direct_claim(const t_u8 fields[77],orchard_peer_binding link)
{
    t_u8 bytes[200]={0};
    __builtin_memcpy(bytes,fields,77);
    orchard_aw_timing t={0};
    t_u8 *master=bytes+24;
    __builtin_memcpy(master,link.remote,6);
    assert(orchard_aw_decode(bytes,77,link.channel,&t) && !orchard_aw_direct_source(&t,&link));
    t_u8 *v=bytes+80;
    bytes[77]=24; bytes[78]=40;
    __builtin_memcpy(v,master,6);
    __builtin_memcpy(v+6,master,6);
    v[12]=v[36]=9;
    v[20]=v[24]=4;
    assert(orchard_aw_decode(bytes,120,link.channel,&t) && orchard_aw_direct_source(&t,&link));
    for (unsigned i=78;i<120;++i)
        assert(!orchard_aw_decode(bytes,i,link.channel,&t));
    for (unsigned i=0;i<40;++i) {
        v[i]^=1;
        assert(orchard_aw_decode(bytes,120,link.channel,&t) && !orchard_aw_direct_source(&t,&link));
        v[i]^=1;
    }
    v[20]=v[24]=0;
    assert(orchard_aw_decode(bytes,120,link.channel,&t) && !t.root_claim);
    v[20]=v[24]=4;
    __builtin_memcpy(bytes+120,bytes+77,43);
    assert(orchard_aw_decode(bytes,163,link.channel,&t) && !t.root_claim);
    bytes[120]=5; bytes[121]=21;
    __builtin_memset(bytes+122,0,78);
    __builtin_memcpy(bytes+128,master,6);
    __builtin_memcpy(bytes+134,v+20,8);
    bytes[144]=20; bytes[145]=6;
    __builtin_memcpy(bytes+147,master,6);
    assert(orchard_aw_decode(bytes,153,link.channel,&t) && orchard_aw_direct_source(&t,&link));
    for (unsigned i=126;i<153;++i) {
        if (i==127 || (i>=142 && i<147)) continue;
        bytes[i]^=1;
        assert(orchard_aw_decode(bytes,153,link.channel,&t) && !t.root_claim);
        bytes[i]^=1;
    }
    for (unsigned i=0;i<42;++i) {
        if (i==40) continue;
        bytes[78]=(t_u8)i;
        assert(orchard_aw_decode(bytes,80+i,link.channel,&t) && !t.root_claim);
    }
    bytes[78]=40;
    assert(orchard_aw_decode(bytes,153,link.channel,&t) && t.root_claim);
    link.remote[1]^=1;
    assert(!orchard_aw_direct_source(&t,&link));
    link.remote[1]^=1;
    __builtin_memcpy(link.local,link.remote,6);
    assert(!orchard_aw_direct_source(&t,&link));
    puts("Election: direct root, 40 field mutations, 41 lengths, duplicate, relay, tree and legacy conflicts.");
}

#ifdef ORCHARD_HOME_36
#include "peer_single_visit.inc"
#endif
static void schedules(void)
{
    narrow_stamps();
    symbol_times();
    static mlan_private peer;
    static orchard_clock_pair storage;
    dispatch=0;
    now+=10000000;
    adapter.priv_num=2;
    adapter.priv[1]=&peer;
    peer=(mlan_private){.adapter=&adapter,.bss_index=1,.bss_type=MLAN_BSS_TYPE_WIFIDIRECT,
        .bss_role=MLAN_BSS_ROLE_STA,.frame_type=MLAN_DATA_FRAME_TYPE_ETH_II,.curr_addr={2,8,0,0,0,1}};
    assert(orchard_publish(&peer));
    orchard_peer_binding link={.remote={2,8,0,0,0,2},.channel=44,.association=orchard_association(&adapter)};
    orchard_stamp(&adapter,link.epoch);
    __builtin_memcpy(link.local,peer.curr_addr,6);
    cross_cases(&link);
    // Synthetic sync and operating-class sequence; arrived() supplies the action header.
    t_u8 fields[77]={4,33,0};
    t_u8 *s=fields+3,*seq=fields+39;
    s[0]=s[3]=44;
    s[1]=56;
    s[5]=s[11]=s[13]=16;
    s[17]=s[18]=s[19]=s[20]=3;
    s[21]=2; s[26]=17; s[27]=4;
    fields[36]=18; fields[37]=38;
    seq[0]=15; seq[1]=3; seq[3]=3; seq[4]=seq[5]=255;
    for (unsigned i=0;i<16;++i) { seq[6+i*2]=44; seq[7+i*2]=115; }
#ifdef ORCHARD_HOME_36
    single_visit(link,fields);
#endif
    pair=&storage;
    now+=1000000;
    exchange(&pair->io[0],9001,now/1000,Valid);
    now+=900000;
    const t_u64 anchor=now/1000;
    exchange(&pair->io[1],9001,anchor,Valid);
    primary_receipts(link,fields);
#ifdef ORCHARD_PEER_EMBEDDED
    embedded_receipts(link,fields);
#endif
    direct_claim(fields,link);
    orchard_aw_timing t={0};
    for (unsigned i=0;i<sizeof(fields);++i)
        assert(!orchard_aw_decode(fields,i,44,&t));
    assert(orchard_aw_decode(fields,sizeof(fields),44,&t) && t.home==65535);
    for (unsigned value=0;value<256;++value) {
        s[0]=(t_u8)value;
        assert(orchard_aw_decode(fields,sizeof(fields),44,&t)==(value==44));
        s[0]=44;
        s[3]=(t_u8)value;
        assert(orchard_aw_decode(fields,sizeof(fields),44,&t)==(value==44));
        s[3]=44;
        s[28]=(t_u8)value;
        assert(orchard_aw_decode(fields,sizeof(fields),44,&t)==(value==0));
        s[28]=0;
    }
    t_u8 extended[120]={4,73,0};
    __builtin_memcpy(extended+3,s,33);
    __builtin_memcpy(extended+36,seq,38);
    extended[76]=18; extended[77]=41;
    __builtin_memcpy(extended+79,seq,38);
    assert(orchard_aw_decode(extended,sizeof(extended),44,&t));
    extended[42]=6;
    assert(!orchard_aw_decode(extended,sizeof(extended),44,&t));
    extended[42]=44;
    extended[119]=1;
    assert(!orchard_aw_decode(extended,sizeof(extended),44,&t));
    t_u8 duplicate[118]={0};
    __builtin_memcpy(duplicate,fields,sizeof(fields));
    __builtin_memcpy(duplicate+77,fields,36);
    assert(!orchard_aw_decode(duplicate,113,44,&t));
    __builtin_memcpy(duplicate+77,fields+36,41);
    assert(!orchard_aw_decode(duplicate,118,44,&t));
    for (unsigned i=0;i<16;++i) { seq[6+i*2]=149; seq[7+i*2]=131; }
    s[0]=s[3]=149;
    assert(!orchard_aw_decode(fields,sizeof(fields),149,&t));
    seq[7]=124; seq[9]=125;
    assert(orchard_aw_decode(fields,sizeof(fields),149,&t) && t.home==3);
    s[0]=s[3]=44;
    assert(!orchard_aw_decode(fields,sizeof(fields),149,&t));
    s[0]=s[3]=6;
    seq[10]=6; seq[11]=81;
    assert(orchard_aw_decode(fields,sizeof(fields),6,&t) && t.home==4);
    s[0]=s[3]=44;
    for (unsigned i=0;i<16;++i) { seq[6+i*2]=44; seq[7+i*2]=115; }
    for (unsigned i=0;i<65536;++i) {
        unsigned match=0,away=0;
        for (unsigned j=0;j<16;++j) {
            if ((i & (1u<<j)) && (i & (1u<<((j+1)%16)))) {
                ++match;
                away+=!(i & (1u<<((j+2)%16)));
            }
        }
        assert(orchard_aw_home_next(i,0)==(match!=0));
        assert(orchard_aw_home_next(i,1)==(match!=0 && !away));
        store16(s+29,(t_u16)i);
        s[1]=56-16*(i&3);
        assert(orchard_aw_decode(fields,sizeof(fields),44,&t) && t.counter==i);
        s[1]^=16;
        assert(!orchard_aw_decode(fields,sizeof(fields),44,&t));
    }
    s[1]=56;
    store16(s+29,65532);
    const t_u64 time2=anchor-500, time1=time2-65536;
    orchard_aw_observation a={0},b={0};
    arrived(&a,&link,fields,time1,0);
    store16(s+29,0); // extended counter wrapped
    assert(orchard_aw_decode(fields,sizeof(fields),link.channel,&t));
    assert(!orchard_aw_finish(&b,&adapter,&link,&t,time2,time2+1001));
    arrived(&b,&link,fields,time2,1);
    orchard_aw_grant result={0};
    for (unsigned i=0;i<14;++i) {
        orchard_aw_observation bad=b;
        switch (i) {
        case 0: ++bad.binding.epoch[1]; break;
        case 1: ++bad.binding.association; break;
        case 2: ++bad.binding.remote[5]; break;
        case 3: ++bad.timing.master[5]; break;
        case 4: bad.timing.home=3; break;
        case 5: bad.early-=6000; bad.late-=6000; break;
        case 6: bad.timing.counter=4; break;
        case 7: bad.timing.guard=1; break;
        case 8: bad.early=bad.late=~(t_u64)0; break;
        case 9: bad.timing.counter=1; break;
        case 10: bad.timing.remaining=64; break;
        case 11: bad.confirmed=anchor+1; break;
        case 12: bad.confirmed=bad.late-1; break;
        case 13: assert(orchard_aw_finish(&bad,&adapter,&link,&t,b.early,b.late)); break;
        }
        assert(!orchard_aw_project(pair,&station,&link,&a,&bad,100,100000,&result));
        assert(!result.slot.end_ns && !pair->consumed);
    }
    // Both observations constrain phase. The next extended window is
    // unusable if even one possible offset predicts a different channel.
    for (unsigned i=3;i<16;++i) { seq[6+i*2]=6; seq[7+i*2]=81; }
    store16(s+29,65532);
    arrived(&a,&link,fields,time1,0);
    store16(s+29,0);
    seq[12]=149; seq[13]=124;
    arrived(&b,&link,fields,time2,1);
    assert(a.timing.home==7 && b.timing.home==7);
    assert(!orchard_aw_project(pair,&station,&link,&a,&b,100,100000,&result));
    s[1]=8;
    store16(s+29,65535);
    arrived(&a,&link,fields,time1,0);
    store16(s+29,3);
    arrived(&b,&link,fields,time2,1);
    assert(!orchard_aw_project(pair,&station,&link,&a,&b,100,100000,&result));
    for (unsigned i=3;i<16;++i) { seq[6+i*2]=44; seq[7+i*2]=115; }
    store16(s+29,65535);
    arrived(&a,&link,fields,time1,0);
    store16(s+29,3);
    arrived(&b,&link,fields,time2,1);
    assert(orchard_aw_project(pair,&station,&link,&a,&b,100,100000,&result));
    assert(result.slot.start_ns>(time2+8192+1024)*1000 &&
           result.slot.end_ns<(time2+8192+16384-1024)*1000);
    assert(!orchard_aw_project(pair,&station,&link,&a,&b,100,100000,&result));
    now=result.slot.start_ns-1;
    assert(!orchard_home_current(&adapter,&result.peer,&result.slot,0,NULL));
    ++now;
    assert(orchard_home_current(&adapter,&result.peer,&result.slot,0,NULL));
    timeline(&result,fields);
    assert(!orchard_home_current(&adapter,&result.peer,&result.slot,0,NULL));
    pair=NULL;
#ifdef ORCHARD_STATION_RING
    prediction_cases(fields);
#endif
    puts("Passed: PSF and MIF headers, consistent truncations, 65536 timestamp flags, clock bounds and stale latches.");
    puts("Passed: 65536 AW counters and masks, adjacent observations, phase ambiguity, clock projection and reconnect.");
}

#ifdef ORCHARD_POLICY_QUEUE
#include "peer_policy_queue.inc"
#else
int main(void)
{
    static orchard_clock_io io[2];
    init();
    now=1000000;
    secondary_addresses();
    now=1000000;
    exchange(io,1,1000,Valid);
    now=2000000;
    exchange(io+1,2,2000,Valid);
    orchard_home_slot slot;
    assert(orchard_clock_slot(&station,&io[0].sample,&io[1].sample,3000,19384,100,100000,&slot));
    puts("Passed: MLAN TSF via IOCTL, real command queues, PCIe packaging and serialized completion.");
    for (unsigned i=0;i<1024;++i) {
        dispatch=i>=512;
        // The previous pair has been drained and is no longer reachable by MLAN.
        __builtin_memset(io,0,sizeof(io));
        now+=1000000;
        exchange(io,3+2*i,now/1000,(enum fault)(1+i%Invalid));
        now+=1000000;
        exchange(io+1,4+2*i,now/1000,Valid);
    }
    assert(completions==2050);
    puts("Passed: 512 direct and 512 main-loop/IRQ failures, each followed by clean queue reuse.");
    pairs();
    addresses();
    schedules();
#ifdef ORCHARD_STATION_RING
    event_cases();
#endif
}
#endif
#endif
