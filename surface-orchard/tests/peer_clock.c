// SPDX-License-Identifier: GPL-2.0-only
// Call the real MLAN command builder and reply handler, no transport or IOCTL.
#include <assert.h>
#include <stdio.h>
#include "mlan.h"
#include "mlan_join.h"
#include "mlan_util.h"
#include "mlan_fw.h"
#include "mlan_main.h"
#ifndef ORCHARD_STOCK_CLOCK
#include "PeerTimebase.h"
#ifdef ORCHARD_PEER_FUSION
#include "peer_clock_owner.inc"
#endif
#endif

static mlan_adapter a;
static mlan_private sta;
static mlan_ioctl_req request;
static mlan_ds_misc_cfg result;
static cmd_ctrl_node node;
static mlan_buffer send, recv;
static struct wire {
    t_u16 length, type;
    HostCmd_DS_COMMAND cmd;
} tx, rx;
static const t_u64 sample = 0x0102030405060731ULL;

static void prepare(void)
{
    result = (mlan_ds_misc_cfg){.sub_command=MLAN_OID_MISC_GET_TSF};
    request = (mlan_ioctl_req){.req_id=MLAN_IOCTL_MISC_CFG,.action=MLAN_ACT_GET,
                                .pbuf=(t_u8 *)&result,.buf_len=sizeof(result)};
    node = (cmd_ctrl_node){.priv=&sta,.cmd_no=HostCmd_CMD_GET_TSF,.pioctl_buf=&request,
                           .cmdbuf=&send,.pmbuf=&send,.respbuf=&recv};
    a.curr_cmd = &node;
#ifndef ORCHARD_STOCK_CLOCK
    orchard_stamp(&a,node.orchard_cmd);
    node.orchard_association=orchard_association(&a);
#endif
    tx.cmd.params.tsf.tsf = ~(t_u64)0;
    assert(wlan_cmd_get_tsf(&sta,&tx.cmd,HostCmd_ACT_GEN_GET)==MLAN_STATUS_SUCCESS);
    assert(tx.cmd.command==0x80 && tx.cmd.size==16);
    tx.cmd.seq_num=HostCmd_SET_SEQ_NO_BSS_INFO(21,sta.bss_num,sta.bss_type);
    tx.type=MLAN_TYPE_CMD;
    tx.length=tx.cmd.size+PCIE_INTF_HEADER_LEN;
    rx=tx;
    rx.cmd.params.tsf.tsf=wlan_cpu_to_le64(sample);
    send=(mlan_buffer){.pbuf=(t_u8 *)&tx,.data_len=tx.length};
    recv=(mlan_buffer){.pbuf=(t_u8 *)&rx,.data_offset=PCIE_INTF_HEADER_LEN,
                       .data_len=rx.cmd.size,.total_pcie_buf_len=sizeof(rx)};
}

static mlan_status complete(void)
{
    return wlan_ret_get_tsf(&sta,&rx.cmd,&request);
}

#ifndef ORCHARD_STOCK_CLOCK
static unsigned denied;
static void reject(void)
{
    t_u32 length=request.data_read_written;
    mlan_ds_misc_cfg before=result;
    assert(complete()==MLAN_STATUS_FAILURE && request.data_read_written==length);
    assert(!__builtin_memcmp(&before,&result,sizeof(result)));
    ++denied;
}

#ifdef ORCHARD_PEER_FUSION
static void claimed(void)
{
    static const mlan_card_info info;
    static const mlan_pcie_card_reg reg;
    static mlan_pcie_card card={.reg=&reg};
    a.pcard_pcie=&card;
    a.pcard_info=&info;
    a.card_type=CARD_TYPE_PCIE8897;
    a.mlan_processing=MTRUE;
    prepare();
    reject();
    a.callbacks.orchard_clock_owner=clock_owner;
    reject();
    a.callbacks.orchard_clock_owner=MNULL;
    a.callbacks.orchard_clock_claims=clock_claims;
    reject();
    clock_callbacks(&a.callbacks);
    for (unsigned i=0;i<2;++i) {
        prepare();
        orchard_tsf_trial *t=&trial_owner;
        t->phase=i?ORCHARD_TSF_SECOND:ORCHARD_TSF_FIRST;
        t->generation=owner_generation=99;
        t->channel=44;
        __builtin_memcpy(t->ap,sta.curr_bss_params.bss_descriptor.mac_address,6);
        __builtin_memcpy(t->local,sta.curr_addr,6);
        orchard_tsf_io *io=&t->io[i];
        io->data=result;
        io->request=request;
        io->request.pbuf=(t_u8 *)&io->data;
        io->request.reserved_1=i+1;
        reject(); // foreign peer response while the station is measuring
        node.pioctl_buf=&io->request;
        --owner_generation;
        assert(wlan_ret_get_tsf(&sta,&rx.cmd,&io->request)==MLAN_STATUS_FAILURE);
        ++owner_generation;
        t->phase=ORCHARD_TSF_FAILED;
        assert(wlan_ret_get_tsf(&sta,&rx.cmd,&io->request)==MLAN_STATUS_FAILURE);
        assert(!io->request.data_read_written && !io->data.param.misc_tsf);
        t->phase=i?ORCHARD_TSF_SECOND:ORCHARD_TSF_FIRST;
        assert(wlan_ret_get_tsf(&sta,&rx.cmd,&io->request)==MLAN_STATUS_SUCCESS);
        assert(io->data.param.misc_tsf==sample && io->request.data_read_written);
        assert(wlan_ret_get_tsf(&sta,&rx.cmd,&io->request)==MLAN_STATUS_FAILURE);
    }
    trial_owner.phase=ORCHARD_TSF_MATCH;
    prepare();
    assert(complete()==MLAN_STATUS_SUCCESS && result.param.misc_tsf==sample);
    puts("Clock routing: two owned replies, missing callbacks, cancellation, collision and late completion.");
}
#endif

static void damaged(void)
{
    prepare();
    assert(!tx.cmd.params.tsf.tsf);
    for (unsigned i=0;i<=65535;++i) {
        if (i==tx.cmd.seq_num) continue;
        rx.cmd.seq_num=(t_u16)i;
        reject();
    }
    rx.cmd.seq_num=tx.cmd.seq_num;
#define DENY(field,bad) do { \
    __typeof__(field) value=(field); (field)=(bad); reject(); (field)=value; \
} while (0)
    DENY(rx.cmd.size,15);
    DENY(rx.cmd.command,HostCmd_CMD_802_11_MAC_ADDRESS);
    DENY(rx.cmd.result,1);
    DENY(rx.cmd.params.tsf.tsf,0);
    DENY(rx.cmd.params.tsf.tsf,~(t_u64)0);
    DENY(tx.cmd.params.tsf.tsf,1);
    DENY(tx.length,17);
    DENY(rx.length,17);
    DENY(recv.data_len,15);
    DENY(recv.data_offset,0);
    DENY(recv.total_pcie_buf_len,19);
    DENY(node.cmd_flag,CMD_F_CANCELED);
    DENY(node.pioctl_buf,NULL);
    DENY(request.req_id,MLAN_IOCTL_RADIO_CFG);
    DENY(request.action,MLAN_ACT_SET);
    DENY(request.bss_index,1);
    DENY(request.status_code,1);
    DENY(request.pbuf,NULL);
    DENY(request.buf_len,sizeof(result)-1);
    DENY(result.sub_command,MLAN_OID_MISC_GET_TSF_INFO);
    DENY(a.radio_on,0);
    DENY(a.scan_processing,1);
    DENY(a.remain_on_channel,1);
    DENY(a.hs_activated,1);
    DENY(sta.media_connected,0);
    DENY(sta.port_open,0);
    DENY(sta.curr_bss_params.bss_descriptor.channel,262);
    DENY(sta.tx_pause,1);
#undef DENY
    orchard_retire(&sta);
    reject();
    assert(orchard_publish(&sta));
    reject();
    prepare();
    orchard_association_changed(&sta);
    reject();
}

static t_u64 now_ns;

static mlan_status read_time(t_void *owner, t_u64 *ns)
{
    assert(owner==&now_ns);
    *ns=now_ns;
    return MLAN_STATUS_SUCCESS;
}

static orchard_clock_sample measure(t_ptr token, t_u64 us, t_u64 before, t_u64 after)
{
    orchard_clock_sample s={0};
    prepare();
    now_ns=before;
    assert(!orchard_clock_begin(&sta,&s,&request));
    request.reserved_1=token;
    assert(orchard_clock_begin(&sta,&s,&request));
    assert(!orchard_clock_begin(&sta,&s,&request));
    assert(!orchard_clock_finish(&sta,&s,&request,token,MLAN_STATUS_PENDING));
    assert(!orchard_clock_finish(&sta,&s,&request,token+1,MLAN_STATUS_SUCCESS));
    mlan_ioctl_req wrong=request;
    assert(!orchard_clock_finish(&sta,&s,&wrong,token,MLAN_STATUS_SUCCESS));
    rx.cmd.params.tsf.tsf=wlan_cpu_to_le64(us);
    now_ns=after;
    assert(complete()==MLAN_STATUS_SUCCESS);
    assert(orchard_clock_finish(&sta,&s,&request,token,MLAN_STATUS_SUCCESS));
    assert(s.tsf_us==us && s.before_ns==before && s.after_ns==after);
    assert(!s.request && !s.result && s.token==token);
    assert(!orchard_clock_finish(&sta,&s,&request,token,MLAN_STATUS_SUCCESS));
    return s;
}

static void unsuccessful_samples(void)
{
    for (unsigned i=0;i<12;i++) {
        orchard_clock_sample s={0};
        prepare();
        request.reserved_1=i+1;
        now_ns=1000000;
        assert(orchard_clock_begin(&sta,&s,&request));
        assert(complete()==MLAN_STATUS_SUCCESS);
        now_ns+=100;
        mlan_status status=MLAN_STATUS_SUCCESS;
        switch (i) {
        case 0: now_ns=1000000; break;
        case 1: now_ns=999999; break;
        case 2: now_ns=2000001; break;
        case 3: request.reserved_1=0; break;
        case 4: request.data_read_written--; break;
        case 5: request.status_code=1; break;
        case 6: result.param.misc_tsf=0; break;
        case 7: result.param.misc_tsf=~(t_u64)0; break;
        case 8: status=MLAN_STATUS_FAILURE; break;
        case 9: orchard_association_changed(&sta); break;
        case 10: request.pbuf=NULL; break;
        case 11: now_ns=0; break;
        }
        assert(!orchard_clock_finish(&sta,&s,&request,i+1,status));
        assert(!s.request && !s.result && !s.tsf_us);
        assert(!orchard_clock_finish(&sta,&s,&request,i+1,MLAN_STATUS_SUCCESS));
    }
}

static void windows(void)
{
    a.callbacks.moal_get_boot_ktime=read_time;
    a.pmoal_handle=&now_ns;
    unsuccessful_samples();
    orchard_clock_sample one=measure(1,1000,999900,1000100);
    orchard_clock_sample two=measure(2,2000,1999900,2000100);
    t_u64 open=3000, close=19384, worst=100000;
    t_u32 ppm=100;
    orchard_home_slot slot={0};
#define SLOT() orchard_clock_slot(&sta,&one,&two,open,close,ppm,worst,&slot)
    assert(SLOT());
    assert(slot.start_ns==3000300 && slot.end_ns==19383000-1839-100);
    assert(slot.channel==44 && slot.association==orchard_association(&a));
    assert(!__builtin_memcmp(slot.bssid,one.bssid,6) && slot.worst_ns==worst);
    const orchard_home_slot before=slot;
#define REFUSE(field,bad) do { \
    __typeof__(field) saved=(field); (field)=(bad); assert(!SLOT()); (field)=saved; \
    assert(!__builtin_memcmp(&before,&slot,sizeof(slot))); \
} while (0)
    REFUSE(one.tsf_us,0);
    REFUSE(one.epoch,0);
    REFUSE(one.channel,6);
    REFUSE(one.bssid[5],7);
    REFUSE(two.token,one.token);
    REFUSE(two.before_ns,one.after_ns);
    REFUSE(two.tsf_us,one.tsf_us);
    REFUSE(two.tsf_us,one.tsf_us-1);
    REFUSE(two.tsf_us,2003);
    REFUSE(two.tsf_us,1997);
    REFUSE(two.tsf_us,~(t_u64)0);
    REFUSE(two.after_ns,3000000);
    REFUSE(two.request,&request);
    REFUSE(now_ns,two.after_ns-1);
    REFUSE(now_ns,slot.end_ns-worst+1);
    REFUSE(a.callbacks.moal_get_boot_ktime,NULL);
    REFUSE(open,close);
    REFUSE(close,open+4);
    REFUSE(close,open+16385);
    REFUSE(worst,0);
    REFUSE(worst,slot.end_ns-slot.start_ns+1);
    REFUSE(ppm,0);
    REFUSE(ppm,1001);
    REFUSE(sta.curr_bss_params.bss_descriptor.channel,6);
    REFUSE(sta.curr_bss_params.bss_descriptor.mac_address[0],6);
    REFUSE(a.scan_processing,1);
    REFUSE(a.radio_on,0);
    t_u64 lo, hi;
    assert(!orchard_clock_bounds(&one,one.tsf_us+65537,100,&lo,&hi));
    orchard_clock_sample edge=one;
    edge.before_ns=~(t_u64)0-200;
    edge.after_ns=~(t_u64)0-100;
    assert(!orchard_clock_bounds(&edge,3000,100,&lo,&hi));
    now_ns=slot.end_ns-worst;
    assert(SLOT());
    orchard_association_changed(&sta);
    assert(!SLOT());
#undef SLOT
#undef REFUSE
    for (unsigned dt=1;dt<=65536;++dt) {
        /* Independent integer oracle for the two fractional endpoints. */
        t_u32 drift=1+(dt%1000);
        assert(orchard_clock_bounds(&one,one.tsf_us+dt,drift,&lo,&hi));
        assert(lo-one.before_ns==(t_u64)(dt-1)*(1000000-drift)/1000);
        assert(hi-one.after_ns==((t_u64)dt*(1000000+drift)+999)/1000);
    }
    puts("Passed: paired TSF bracketing, 65536 clock horizons, stale, failed and late callbacks.");
}
#endif

int main(void)
{
    assert(__builtin_offsetof(struct wire,cmd)==PCIE_INTF_HEADER_LEN);
    a.priv_num=1;
    a.priv[0]=&sta;
    a.ops.intf_header_len=PCIE_INTF_HEADER_LEN;
    a.radio_on=MTRUE;
    a.ps_state=PS_STATE_AWAKE;
    a.hw_status=WlanHardwareStatusReady;
    sta=(mlan_private){.adapter=&a,.bss_role=MLAN_BSS_ROLE_STA,.bss_type=MLAN_BSS_TYPE_STA,
                       .frame_type=MLAN_DATA_FRAME_TYPE_ETH_II,.media_connected=MTRUE,
                       .port_open=MTRUE,.bss_mode=MLAN_BSS_MODE_INFRA,.curr_addr={2,1,2,3,4,5}};
    sta.curr_bss_params.bss_descriptor.mac_address[0]=2;
    sta.curr_bss_params.bss_descriptor.channel=44;
#ifdef ORCHARD_STOCK_CLOCK
    prepare();
#ifdef ORCHARD_PEER_FUSION
    assert(complete()==MLAN_STATUS_FAILURE && !result.param.misc_tsf);
    assert(!request.data_read_written && !tx.cmd.params.tsf.tsf);
    puts("Mapped station: zero request; refused an unowned clock response.");
#else
    assert(complete()==MLAN_STATUS_SUCCESS && result.param.misc_tsf==sample);
    assert(!request.data_read_written && tx.cmd.params.tsf.tsf==~(t_u64)0);
    puts("Reference: TSF copied but no completed length; builder leaves request payload to caller.");
#endif
#else
    assert(orchard_publish(&sta));
    assert(wlan_cmd_get_tsf(&sta,&tx.cmd,HostCmd_ACT_GEN_GET)==MLAN_STATUS_FAILURE);
    orchard_association_changed(&sta);
    assert(wlan_cmd_get_tsf(&sta,&tx.cmd,HostCmd_ACT_GEN_SET)==MLAN_STATUS_FAILURE);
#ifdef ORCHARD_PEER_FUSION
    claimed();
#endif
    damaged();
    for (unsigned low=0;low<=65535;++low) {
        prepare();
        t_u64 value=(sample & ~(t_u64)65535)|low;
        rx.cmd.params.tsf.tsf=wlan_cpu_to_le64(value);
        assert(complete()==MLAN_STATUS_SUCCESS && result.param.misc_tsf==value);
        assert(request.data_read_written==__builtin_offsetof(mlan_ds_misc_cfg,param.misc_tsf)+8);
        reject();
    }
    printf("Passed: all 65536 TSF low words and %u rejected replies or repeats.\n",denied);
    windows();
#endif
}
