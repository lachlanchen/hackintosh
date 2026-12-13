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
#include "PeerSampler.h"
#include "mlan_pcie.c"

static mlan_adapter adapter;
static mlan_private station;
static mlan_pcie_card card;
static cmd_ctrl_node node;
static mlan_buffer tx, rx;
static t_u8 out[WLAN_UPLD_SIZE], in[WLAN_UPLD_SIZE];
static t_u64 now;
static int locked, mapped, timer, writes, completions;
static int dispatch;
static orchard_clock_io *pending;
static orchard_clock_io overlap;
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
    *stamp=now;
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
    assert(c==&adapter && locked && !mapped && !timer && pending && !card.cmdrsp_buf);
    assert(orchard_clock_completed(&station,pending,r,status));
    assert(!orchard_clock_completed(&station,pending,r,status));
    assert(!orchard_clock_issue(&station,&overlap,7) && !overlap.sample.before_ns);
    assert(!pending->sample.request);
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
    assert(orchard_publish(&station));
    orchard_association_changed(&station);
}

enum fault {Valid, Tag, Short, Failed, Late, Rejoin, Scan, Cancel, Invalid};

static void exchange(orchard_clock_io *op,t_ptr id,t_u64 tsf,enum fault fault)
{
    writes=0;
    pending=op;
    int before=completions;
    assert(orchard_clock_issue(&station,op,id));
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
    assert(!orchard_clock_issue(&station,&overlap,7) && !overlap.sample.before_ns);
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

int main(void)
{
    static orchard_clock_io io[2];
    init();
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
}
