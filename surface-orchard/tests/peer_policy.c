// SPDX-License-Identifier: GPL-2.0-only
// Both vendor handlers, with a host transport in place of the PCIe ring.
#include <assert.h>
#include <stdio.h>
#define wlan_prepare_cmd policy_transport
#include "mlan_misc.c"
#undef wlan_prepare_cmd
#include "PeerPolicy.h"

static mlan_adapter a;
static mlan_private sta, peer;
static orchard_policy_query q;
static cmd_ctrl_node node;
static mlan_buffer send, recv;
static struct wire {
    t_u16 length,type;
    HostCmd_DS_COMMAND cmd;
} tx,rx;
static unsigned queued;

mlan_status policy_transport(pmlan_private priv,t_u16 command,t_u16 action,t_u32 oid,
                             t_void *io,t_void *data)
{
    assert(priv==&sta && command==HostCmd_CMD_MULTI_CHAN_POLICY && !oid);
    assert(io==&q.request && action==HostCmd_ACT_GEN_GET && data==&q.data.param.multi_chan_policy);
    assert(!a.curr_cmd);
    node=(cmd_ctrl_node){.priv=priv,.cmd_no=command,.pioctl_buf=io,
                         .cmdbuf=&send,.pmbuf=&send,.respbuf=&recv};
    orchard_stamp(&a,node.orchard_cmd);
    node.orchard_association=orchard_association(&a);
    a.curr_cmd=&node;
    __builtin_memset(&tx,0,sizeof(tx));
    assert(wlan_cmd_multi_chan_policy(priv,&tx.cmd,action,data)==MLAN_STATUS_SUCCESS);
    assert(tx.cmd.command==0x0121 && tx.cmd.size==12 &&
           tx.cmd.params.multi_chan_policy.action==HostCmd_ACT_GEN_GET &&
           !tx.cmd.params.multi_chan_policy.policy);
    tx.cmd.seq_num=HostCmd_SET_SEQ_NO_BSS_INFO(21,priv->bss_num,priv->bss_type);
    tx.type=MLAN_TYPE_CMD;
    tx.length=tx.cmd.size+PCIE_INTF_HEADER_LEN;
    rx=tx;
    send=(mlan_buffer){.pbuf=(t_u8 *)&tx,.data_len=tx.length};
    recv=(mlan_buffer){.pbuf=(t_u8 *)&rx,.data_offset=PCIE_INTF_HEADER_LEN,
                       .data_len=rx.cmd.size,.total_pcie_buf_len=sizeof(rx)};
    ++queued;
    return MLAN_STATUS_SUCCESS;
}

static void reset(void)
{
    __builtin_memset(&q,0,sizeof(q));
    a.curr_cmd=MNULL;
    a.card_type=CARD_TYPE_PCIE8897;
    a.fw_cap_info=a.init_para.dev_cap_mask=1u<<15;
    a.priv_num=2;
    a.ops.intf_header_len=PCIE_INTF_HEADER_LEN;
    a.hw_status=WlanHardwareStatusReady;
    a.ps_state=PS_STATE_AWAKE;
    a.radio_on=MTRUE;
    a.priv[0]=&sta;
    a.priv[1]=&peer;
    sta.adapter=peer.adapter=&a;
    sta.bss_mode=MLAN_BSS_MODE_INFRA;
    sta.media_connected=sta.port_open=1;
    sta.bss_type=MLAN_BSS_TYPE_STA;
    peer.bss_index=1;
    peer.bss_type=MLAN_BSS_TYPE_WIFIDIRECT;
    sta.curr_addr[0]=2;
    peer.curr_addr[0]=6;
    sta.curr_bss_params.bss_descriptor.channel=36;
    sta.curr_bss_params.bss_descriptor.mac_address[0]=4;
    a.orchard_epoch[0]=a.orchard_epoch[1]=1;
    a.orchard_association=7;
}

static void start(void)
{
    assert(orchard_policy_begin(&q,&a,21)==&q.request);
    assert(!orchard_policy_begin(&q,&a,22));
    assert(wlan_misc_ioctl_multi_chan_policy(&a,&q.request)==MLAN_STATUS_PENDING);
    assert(!orchard_policy_result(&q,&a,&q.request,21,MLAN_STATUS_SUCCESS));
}

static void refused(void)
{
    assert(orchard_policy_reply(&q,&sta,&rx.cmd,&q.request)==MLAN_STATUS_FAILURE);
    assert(!q.request.data_read_written && !q.data.param.multi_chan_policy);
    assert(!orchard_policy_result(&q,&a,&q.request,21,MLAN_STATUS_SUCCESS));
}

int main(void)
{
    assert(__builtin_offsetof(struct wire,cmd)==PCIE_INTF_HEADER_LEN);
    reset();
    assert(!orchard_policy_begin(&q,&a,0));
#define NO_START(field,value) do { __typeof__(field) old=(field); (field)=(value); \
    assert(!orchard_policy_begin(&q,&a,21)); (field)=old; reset(); } while (0)
    NO_START(a.card_type,0);
    NO_START(a.fw_cap_info,0);
    NO_START(a.fw_cap_info,~(t_u32)0);
    NO_START(a.init_para.dev_cap_mask,0);
    NO_START(a.curr_cmd,&node);
    NO_START(a.enable_net_mon,1);
    NO_START(a.dfs_repeater,1);
    NO_START(a.scan_processing,1);
    NO_START(a.remain_on_channel,1);
    NO_START(a.pending_clean,1);
    NO_START(a.surprise_removed,1);
    NO_START(peer.curr_addr[0],sta.curr_addr[0]);
    NO_START(peer.curr_addr[0],sta.curr_bss_params.bss_descriptor.mac_address[0]);
    NO_START(sta.port_open,0);
    NO_START(peer.media_connected,1);
    assert(!queued);
    for (unsigned value=0;value<=0xffffu;++value) {
        reset();
        a.mc_policy=!(value&1);
        start();
        q.request.data_read_written=ORCHARD_POLICY_SIZE;
        assert(!orchard_policy_result(&q,&a,&q.request,21,MLAN_STATUS_SUCCESS));
        q.request.data_read_written=0;
        rx.cmd.params.multi_chan_policy.policy=wlan_cpu_to_le16(value);
        if (value>1) refused();
        else {
            assert(orchard_policy_reply(&q,&sta,&rx.cmd,&q.request)==MLAN_STATUS_SUCCESS);
            assert(orchard_policy_reply(&q,&sta,&rx.cmd,&q.request)==MLAN_STATUS_FAILURE);
            assert(!orchard_policy_result(&q,&a,&q.request,22,MLAN_STATUS_SUCCESS));
            assert(!orchard_policy_result(&q,&a,&q.request,21,MLAN_STATUS_PENDING));
            assert(!orchard_policy_result(&q,&a,&q.request,21,MLAN_STATUS_FAILURE));
            assert(orchard_policy_result(&q,&a,&q.request,21,MLAN_STATUS_SUCCESS)==
                   (value ? ORCHARD_POLICY_ON : ORCHARD_POLICY_OFF));
            q.data.param.multi_chan_policy^=1;
            assert(!orchard_policy_result(&q,&a,&q.request,21,MLAN_STATUS_SUCCESS));
            q.data.param.multi_chan_policy^=1;
            ++a.orchard_association;
            assert(!orchard_policy_result(&q,&a,&q.request,21,MLAN_STATUS_SUCCESS));
        }
        assert(a.mc_policy==!(value&1));
    }
    reset();
    start();
    rx.cmd.params.multi_chan_policy.policy=1;
#define CHANGE(field,value) do { __typeof__(field) old=(field); (field)=(value); refused(); (field)=old; } while (0)
    CHANGE(tx.cmd.params.multi_chan_policy.action,HostCmd_ACT_GEN_SET);
    CHANGE(rx.cmd.params.multi_chan_policy.action,HostCmd_ACT_GEN_SET);
    CHANGE(tx.cmd.params.multi_chan_policy.policy,1);
    CHANGE(rx.cmd.command,0);
    CHANGE(rx.cmd.result,1);
    CHANGE(rx.cmd.size,11);
    CHANGE(rx.cmd.seq_num,22);
    CHANGE(recv.total_pcie_buf_len,15);
    CHANGE(node.cmd_flag,CMD_F_CANCELED);
    CHANGE(node.priv,&peer);
    CHANGE(node.pioctl_buf,MNULL);
    CHANGE(node.orchard_cmd[1],3);
    CHANGE(node.orchard_association,6);
    CHANGE(q.request.action,MLAN_ACT_SET);
    CHANGE(q.request.reserved_1,0);
    CHANGE(q.request.buf_len,0);
    CHANGE(q.request.bss_index,1);
    CHANGE(q.request.status_code,1);
    CHANGE(q.request.pbuf,MNULL);
    CHANGE(q.data.sub_command,MLAN_OID_MISC_GET_TSF);
    CHANGE(a.orchard_epoch[0],3);
    CHANGE(a.orchard_epoch[1],3);
    CHANGE(a.orchard_association,8);
    CHANGE(sta.curr_bss_params.bss_descriptor.channel,6);
    CHANGE(sta.curr_bss_params.bss_descriptor.mac_address[1],8);
    CHANGE(sta.curr_addr[1],8);
    CHANGE(peer.curr_addr[1],8);
    assert(queued==65537);
    puts("DRCS GET: two defined policies, 65534 other values and stale replies refused. No SET.");
    return 0;
}
