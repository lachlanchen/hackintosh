// SPDX-License-Identifier: GPL-2.0-only
// Keep the real station IOCTL, builder and response decoder. The only
// transport is a pair of in-memory PCIe envelopes.
#include <assert.h>
#include <stddef.h>
#include "mlan.h"
#include "mlan_join.h"
#include "mlan_util.h"
#include "mlan_fw.h"
#include "mlan_main.h"

static mlan_adapter card;
static mlan_private sta;
static struct packet { t_u16 length,type; HostCmd_DS_COMMAND body; } sent,received;
static cmd_ctrl_node command;
static mlan_buffer tx,rx;
static const t_u8 initial[6]={0x00,1,2,3,4,5};
static t_u8 wanted[6];

static t_void *copy_bytes(t_void *handle,t_void *out,const t_void *in,t_u32 size,t_u32 capacity) {
    assert(!handle && size==6 && size<=capacity);
    return __builtin_memcpy(out,in,size);
}

static mlan_status enqueue(pmlan_private priv,t_u16 id,t_u16 action,t_u32 oid,t_void *request,t_void *data) {
    assert(priv==&sta && id==HostCmd_CMD_802_11_MAC_ADDRESS && !oid && !data && request);
    assert(!card.curr_cmd);
    sent=(struct packet){0};
    assert(wlan_cmd_802_11_mac_address(priv,&sent.body,action,request)==MLAN_STATUS_SUCCESS);
    assert(sent.body.command==id && sent.body.params.mac_addr.action==action);
    assert(sent.body.size==S_DS_GEN+sizeof(HostCmd_DS_802_11_MAC_ADDRESS));
    const t_u8 empty[6]={0};
    const int write=action==HostCmd_ACT_GEN_SET;
    assert(!__builtin_memcmp(sent.body.params.mac_addr.mac_addr,write ? wanted : empty,6));
    sent.body.seq_num=HostCmd_SET_SEQ_NO_BSS_INFO(write?255:0,0,MLAN_BSS_TYPE_STA);
    sent.length=sent.body.size+PCIE_INTF_HEADER_LEN;
    sent.type=MLAN_TYPE_CMD;
    tx=(mlan_buffer){.pbuf=(t_u8 *)&sent,.data_len=sent.length};
    received=sent;
    __builtin_memcpy(received.body.params.mac_addr.mac_addr,wanted,6);
    rx=(mlan_buffer){.pbuf=(t_u8 *)&received,.data_offset=PCIE_INTF_HEADER_LEN,
                     .data_len=received.body.size,.total_pcie_buf_len=sizeof(received)};
    command=(cmd_ctrl_node){.priv=priv,.cmd_no=id,.cmdbuf=&tx,.pmbuf=&tx,
                            .respbuf=&rx,.pioctl_buf=request};
    card.curr_cmd=&command;
    return MLAN_STATUS_SUCCESS;
}

#define wlan_prepare_cmd enqueue
#include "mlan_sta_ioctl.c"
#undef wlan_prepare_cmd

void *address_fixture(const t_u8 *expected) {
    assert(!card.curr_cmd && __builtin_offsetof(struct packet,body)==PCIE_INTF_HEADER_LEN);
    card.priv_num=1;
    card.priv[0]=&sta;
    card.callbacks.moal_memcpy_ext=copy_bytes;
    card.ops.intf_header_len=PCIE_INTF_HEADER_LEN;
    sta.adapter=&card;
    sta.frame_type=MLAN_DATA_FRAME_TYPE_ETH_II;
    sta.bss_type=MLAN_BSS_TYPE_STA;
    sta.bss_role=MLAN_BSS_ROLE_STA;
    __builtin_memcpy(sta.curr_addr,initial,6);
    __builtin_memcpy(wanted,expected,6);
    return &card;
}

mlan_status mlan_ioctl(t_void *adapter,pmlan_ioctl_req req) {
    assert(adapter==&card && !card.curr_cmd && req && !req->bss_index && req->req_id==MLAN_IOCTL_BSS);
    assert(req->buf_len==sizeof(mlan_ds_bss) && ((mlan_ds_bss *)req->pbuf)->sub_command==MLAN_OID_BSS_MAC_ADDR);
    mlan_status status=wlan_bss_ioctl_mac_address(&card,req);
    assert(status==MLAN_STATUS_PENDING);
    assert(!__builtin_memcmp(sta.curr_addr,req->action==MLAN_ACT_SET ? initial : wanted,6));
    return status;
}

mlan_status address_reply(mlan_ioctl_req *req,unsigned fault) {
    assert(req && card.curr_cmd && command.pioctl_buf==req);
    HostCmd_DS_COMMAND *r=&received.body;
    switch (fault) {
    case 1: r->params.mac_addr.mac_addr[5]^=1; break;
    case 2: r->params.mac_addr.action^=1; break;
    case 3: r->result=1; break;
    case 4: r->seq_num^=1; break;
    case 5: --r->size; break;
    case 6: --rx.data_len; break;
    case 7: command.cmd_flag|=CMD_F_CANCELED; break;
    case 8: --sent.length; break;
    case 9: card.priv_num=2; break;
    case 10: command.pioctl_buf=NULL; break;
    case 11: r->params.mac_addr.mac_addr[0]|=1; break;
    case 12: sent.body.seq_num^=1; break;
    }
    mlan_status status=wlan_ret_802_11_mac_address(&sta,r,req);
    assert(status==(fault ? MLAN_STATUS_FAILURE : MLAN_STATUS_SUCCESS));
    assert(!__builtin_memcmp(sta.curr_addr,fault && req->action==MLAN_ACT_SET ? initial : wanted,6));
    card.curr_cmd=NULL;
    return status;
}
