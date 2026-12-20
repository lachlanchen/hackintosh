// SPDX-License-Identifier: GPL-2.0-only
// Compile the same input against the unmodified and isolated MLAN handlers.
#include <assert.h>
#include <stdio.h>
#include "mlan.h"
#include "mlan_join.h"
#include "mlan_util.h"
#include "mlan_fw.h"
#include "mlan_main.h"
#ifndef ORCHARD_STOCK_DWELL
#include "PeerLifetime.h"
#endif

static mlan_adapter a;
static mlan_private sta, peer;
static mlan_ds_radio_cfg radio;
static mlan_ioctl_req req;
static cmd_ctrl_node node;
static mlan_buffer send, recv;
static struct wire {
    t_u16 length, type;
    HostCmd_DS_COMMAND cmd;
} tx, rx;

static void packet(mlan_ioctl_req *request)
{
    node=(cmd_ctrl_node){.priv=&peer, .cmd_no=HostCmd_CMD_802_11_REMAIN_ON_CHANNEL,
                         .cmdbuf=&send, .pmbuf=&send, .respbuf=&recv, .pioctl_buf=request};
    a.curr_cmd=&node;
    mlan_ds_radio_cfg *r=(mlan_ds_radio_cfg *)request->pbuf;
    mlan_ds_remain_chan *cfg=&r->param.remain_chan;
#ifndef ORCHARD_STOCK_DWELL
    orchard_stamp(&a,node.orchard_cmd);
    __builtin_memset(&tx.cmd.params.remain_on_chan,0xab,sizeof(HostCmd_DS_REMAIN_ON_CHANNEL));
#endif
    const mlan_status result=wlan_cmd_remain_on_channel(&peer,&tx.cmd,HostCmd_ACT_GEN_SET,cfg);
    if (result!=MLAN_STATUS_SUCCESS)
        fprintf(stderr,"C bridge: id=%llu remove=%u ch=%u ms=%u status=%u band=%u active=%u link=%u port=%u\n",
                (unsigned long long)request->reserved_1,cfg->remove,cfg->channel,cfg->remain_period,
                cfg->status,*(t_u8 *)&cfg->bandcfg,a.remain_on_channel,sta.media_connected,sta.port_open);
    assert(result==MLAN_STATUS_SUCCESS);
    tx.cmd.seq_num=HostCmd_SET_SEQ_NO_BSS_INFO(17,peer.bss_num,peer.bss_type);
    tx.type=MLAN_TYPE_CMD;
    tx.length=tx.cmd.size+PCIE_INTF_HEADER_LEN;
    rx=tx;
    send=(mlan_buffer){.pbuf=(t_u8 *)&tx,.data_len=tx.length};
    recv=(mlan_buffer){.pbuf=(t_u8 *)&rx,.data_offset=PCIE_INTF_HEADER_LEN,
                       .data_len=rx.cmd.size,.total_pcie_buf_len=sizeof(rx)};
}

static void command(unsigned ch, unsigned ms, int remove)
{
    a.remain_on_channel=remove;
    radio=(mlan_ds_radio_cfg){.sub_command=MLAN_OID_REMAIN_CHAN_CFG};
    mlan_ds_remain_chan *cfg=&radio.param.remain_chan;
    cfg->remove=remove;
    cfg->channel=ch;
    cfg->remain_period=ms;
    cfg->bandcfg.chanBand=ch>14 ? BAND_5GHZ : BAND_2GHZ;
    req=(mlan_ioctl_req){.req_id=MLAN_IOCTL_RADIO_CFG,.action=MLAN_ACT_SET,.bss_index=1,
                         .pbuf=(t_u8 *)&radio,.buf_len=sizeof(radio)};
    packet(&req);
}

static mlan_status complete(void)
{
    return wlan_ret_remain_on_channel(&peer,&rx.cmd,&req);
}

#ifndef ORCHARD_STOCK_DWELL
extern void test_visit(void);
extern void test_failed_return(void);
mlan_status test_dwell(mlan_ioctl_req *request, unsigned damage)
{
    packet(request);
    if (damage) rx.cmd.params.remain_on_chan.status=1;
    return wlan_ret_remain_on_channel(&peer,&rx.cmd,request);
}

static unsigned faults;
static void reject(void)
{
    t_u8 flag=a.remain_on_channel;
    mlan_ds_radio_cfg before=radio;
    assert(complete()==MLAN_STATUS_FAILURE && !req.data_read_written);
    assert(!__builtin_memcmp(&before,&radio,sizeof(radio)) && a.remain_on_channel==flag);
    ++faults;
}

#define CHANGE(field,value) do { \
    __typeof__(field) original=(field); \
    (field)=(value); reject(); (field)=original; \
} while (0)

static void damaged(int remove)
{
    command(remove?0:44,remove?0:12,remove);
    for (unsigned tag=0; tag<=65535; ++tag)
        if (tag!=tx.cmd.seq_num) CHANGE(rx.cmd.seq_num,tag);
    for (unsigned side=0; side<2; ++side) {
        t_u8 *p=(t_u8 *)(side?&tx.cmd:&rx.cmd);
        for (unsigned i=0; i<tx.cmd.size; ++i)
            for (unsigned bit=0; bit<8; ++bit)
                CHANGE(p[i],p[i]^(1u<<bit));
    }
    CHANGE(a.curr_cmd,NULL);
    CHANGE(a.hw_status,WlanHardwareStatusInitializing);
    CHANGE(node.cmd_flag,CMD_F_HOSTCMD);
    CHANGE(node.cmd_flag,CMD_F_CANCELED);
    CHANGE(node.priv,&sta);
    CHANGE(node.pioctl_buf,NULL);
    CHANGE(node.orchard_cmd[0],0);
    CHANGE(node.orchard_cmd[1],0);
    CHANGE(node.respbuf,&send);
    CHANGE(recv.total_pcie_buf_len,tx.length-1);
    CHANGE(recv.data_len,recv.data_len-1);
    CHANGE(send.data_len,send.data_len+1);
    CHANGE(rx.length,rx.length-1);
    CHANGE(send.pbuf,recv.pbuf);
    CHANGE(send.pbuf,recv.pbuf+1);
    CHANGE(send.pbuf,(t_u8 *)((t_ptr)-2));
    CHANGE(req.req_id,MLAN_IOCTL_BSS);
    CHANGE(req.bss_index,0);
    CHANGE(req.action,MLAN_ACT_GET);
    CHANGE(req.pbuf,NULL);
    CHANGE(req.buf_len,sizeof(radio)-1);
    CHANGE(radio.sub_command,0);
    CHANGE(radio.param.remain_chan.status,2);
    CHANGE(radio.param.remain_chan.remove,!remove);
    CHANGE(radio.param.remain_chan.channel,149);
    CHANGE(radio.param.remain_chan.remain_period,9);
    if (!remove) {
        CHANGE(a.scan_processing,1);
        CHANGE(sta.media_connected,0);
        CHANGE(sta.port_open,0);
        CHANGE(peer.media_connected,1);
        CHANGE(peer.curr_addr[0],sta.curr_addr[0]);
    }
    orchard_retire(&peer);
    assert(orchard_publish(&peer));
    reject();
}

static void visits(void)
{
    for (unsigned i=0; i<256; ++i) {
        for (unsigned ms=0; ms<=17; ++ms) {
            mlan_ds_remain_chan cfg={.channel=i,.remain_period=ms};
            cfg.bandcfg.chanBand=i>14 ? BAND_5GHZ : BAND_2GHZ;
            a.remain_on_channel=0;
            const int valid=(i==6 || i==44 || i==149) && ms && ms<=16;
            assert((wlan_cmd_remain_on_channel(&peer,&tx.cmd,HostCmd_ACT_GEN_SET,&cfg)==MLAN_STATUS_SUCCESS)==valid);
            assert(wlan_cmd_remain_on_channel(&sta,&tx.cmd,HostCmd_ACT_GEN_SET,&cfg)==MLAN_STATUS_FAILURE);
            assert(wlan_cmd_remain_on_channel(&peer,&tx.cmd,HostCmd_ACT_GEN_GET,&cfg)==MLAN_STATUS_FAILURE);
            if (!valid) continue;
            command(i,ms,0);
            assert(complete()==MLAN_STATUS_SUCCESS && a.remain_on_channel);
            assert(req.data_read_written==sizeof(radio));
            assert(radio.param.remain_chan.channel==i && radio.param.remain_chan.remain_period==ms);
            assert(complete()==MLAN_STATUS_FAILURE);
            sta.media_connected=0;
            command(0,0,1);
            assert(complete()==MLAN_STATUS_SUCCESS && !a.remain_on_channel);
            assert(complete()==MLAN_STATUS_FAILURE);
            sta.media_connected=1;
        }
    }
}
#endif

int main(void)
{
    assert(__builtin_offsetof(struct wire,cmd)==PCIE_INTF_HEADER_LEN);
    a.priv_num=2;
    a.ops.intf_header_len=PCIE_INTF_HEADER_LEN;
    a.hw_status=WlanHardwareStatusReady;
    a.priv[0]=&sta; a.priv[1]=&peer;
    sta.adapter=peer.adapter=&a;
    sta.media_connected=sta.port_open=1;
    sta.bss_type=MLAN_BSS_TYPE_STA;
    peer.bss_index=1; peer.bss_type=MLAN_BSS_TYPE_WIFIDIRECT;
    sta.curr_addr[0]=2; peer.curr_addr[0]=6;
#ifdef ORCHARD_STOCK_DWELL
    command(44,12,0);
    rx.cmd.params.remain_on_chan.status=1;
    assert(complete()==MLAN_STATUS_SUCCESS && a.remain_on_channel);
    command(44,12,0);
    rx.cmd.params.remain_on_chan.action=HostCmd_ACT_GEN_GET;
    assert(complete()==MLAN_STATUS_SUCCESS && a.remain_on_channel);
    puts("Reproduced the stock adapter flag on nonzero status and GET.");
#else
    assert(orchard_publish(&sta) && orchard_publish(&peer));
    test_failed_return();
    assert(a.remain_on_channel);
    damaged(0);
    damaged(1);
    visits();
    test_visit();
    assert(a.remain_on_channel);
    mlan_ds_remain_chan retry={.channel=6,.remain_period=1};
    assert(wlan_cmd_remain_on_channel(&peer,&tx.cmd,HostCmd_ACT_GEN_SET,&retry)==MLAN_STATUS_FAILURE);
    printf("Passed: %u rejected dwell replies, 4608 request pairs, 48 visits with removal after link loss.\n",faults);
#endif
    return 0;
}
