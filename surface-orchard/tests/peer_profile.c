// SPDX-License-Identifier: GPL-2.0-only
// Start at the hardware-spec callback. Run the vendor's table allocator,
// port setup and command builders without registering any real device.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "mlan.h"
#include "mlan_join.h"
#include "mlan_util.h"
#include "mlan_fw.h"
#include "mlan_main.h"
#include "mlan_pcie.h"
#include "PeerProfile.h"
#ifdef ORCHARD_STATION_DEFAULTS
#include "StationDefaults.h"
#endif
#include "PeerLifetime.h"
#if defined(ORCHARD_HOST_MAILBOX) || defined(ORCHARD_ROLE_SURVEY)
#define PROFILE_WORKER 1
#include "PeerSecondary.h"
#endif
#ifdef ORCHARD_ROLE_SURVEY
#include "RoleLink.h"
#endif

static mlan_adapter a;
static mlan_private station;
static unsigned allocations, locks, lock_attempts, fail_at, requests, failed_init;
static unsigned fail_memory, memory_attempts;
#ifdef PROFILE_WORKER
static orchard_secondary secondary;
static int published;

static void publish(void *ctx,int ok)
{
#ifdef ORCHARD_LOCAL_ROLE
    if (!ok) fprintf(stderr,"Local role refused: issued=%u completed=%u active=%u failed=%u cancelled=%u shared=%u\n",
                     secondary.issued,secondary.completed,secondary.active,secondary.failed,secondary.cancelled,secondary.shared);
#endif
    assert(ctx==&a && ok && !published && orchard_commands_drained(&a,MTRUE));
    ++published;
}

static mlan_status returned(void *ctx,mlan_ioctl_req *request,mlan_status status)
{
    assert(ctx==&a && !published && status==MLAN_STATUS_SUCCESS);
    assert(orchard_host_secondary_return(&secondary,&a,request,status));
    return MLAN_STATUS_SUCCESS;
}
#endif

static mlan_status reserve(void *ctx,t_u32 n,t_u32 flags,t_u8 **out)
{
    assert(ctx==&a && flags==MLAN_MEM_DEF);
    if (++memory_attempts==fail_memory) return MLAN_STATUS_FAILURE;
    *out=calloc(1,n);
    assert(*out && ++allocations<=4);
    return MLAN_STATUS_SUCCESS;
}

static mlan_status release(void *ctx,t_u8 *p)
{
    assert(ctx==&a && allocations && p);
    --allocations;
    free(p);
    return MLAN_STATUS_SUCCESS;
}

static mlan_status make_lock(void *ctx,void **out)
{
    assert(ctx==&a && out && !*out);
    if (++lock_attempts==fail_at) return MLAN_STATUS_FAILURE;
    *out=calloc(1,1);
    assert(*out);
    ++locks;
    return MLAN_STATUS_SUCCESS;
}

static mlan_status drop_lock(void *ctx,void *p)
{
    assert(ctx==&a && p && locks && !*(t_u8 *)p);
    --locks;
    free(p);
    return MLAN_STATUS_SUCCESS;
}

static mlan_status acquire(void *ctx,void *p)
{
    assert(ctx==&a && p && !*(t_u8 *)p);
    *(t_u8 *)p=1;
    return MLAN_STATUS_SUCCESS;
}

static mlan_status release_lock(void *ctx,void *p)
{
    assert(ctx==&a && p && *(t_u8 *)p);
    *(t_u8 *)p=0;
    return MLAN_STATUS_SUCCESS;
}

static void *fill(void *ctx,void *p,t_u8 byte,t_u32 n)
{
    assert(ctx==&a);
    return __builtin_memset(p,byte,n);
}

static void *copy(void *ctx,void *to,const void *from,t_u32 n)
{
    assert(ctx==&a);
    return __builtin_memcpy(to,from,n);
}

static void *bounded(void *ctx,void *to,const void *from,t_u32 n,t_u32 size)
{
    assert(n<=size);
    return copy(ctx,to,from,n);
}

static void *move_bytes(void *ctx,void *to,const void *from,t_u32 n)
{
    assert(ctx==&a);
    return __builtin_memmove(to,from,n);
}

static t_u16 read16(const void *p) { t_u16 v; __builtin_memcpy(&v,p,2); return v; }
static t_u32 read32(const void *p) { t_u32 v; __builtin_memcpy(&v,p,4); return v; }
static void write16(void *p,t_u16 v) { __builtin_memcpy(p,&v,2); }
static void write32(void *p,t_u32 v) { __builtin_memcpy(p,&v,4); }
static mlan_status stamp(t_u64 *ns) { *ns=12000000; return MLAN_STATUS_SUCCESS; }
static mlan_status boot_time(void *ctx,t_u64 *ns) { assert(ctx==&a); return stamp(ns); }
static mlan_status wall(void *ctx,t_u32 *s,t_u32 *us)
{
    assert(ctx==&a);
    *s=0; *us=12000;
    return MLAN_STATUS_SUCCESS;
}

static mlan_status hardware(void *ctx,mlan_status status,mlan_hw_info *hw,mlan_bss_tbl *table)
{
    assert(ctx==&a && a.priv_num==1 && a.priv[0]==&station && !a.priv[1] && !requests++);
    return orchard_pair_profile(a.card_type,status,hw,table);
}

static mlan_status finished(void *ctx,mlan_status status)
{
#ifdef PROFILE_WORKER
    if (status==MLAN_STATUS_SUCCESS) {
        assert(ctx==&a && !published && !failed_init && wlan_is_cmd_pending(&a));
        assert(orchard_host_secondary_start(&secondary,&a,publish));
        return MLAN_STATUS_SUCCESS;
    }
#endif
    assert(ctx==&a && status==MLAN_STATUS_FAILURE && !failed_init++);
    return MLAN_STATUS_SUCCESS;
}

// The second BSS starts after the station's rate query, independently
// of whether this board requests an antenna report.
#ifdef ORCHARD_PAIRED_ANTENNA
enum { Region=5, FirstEnd=10, MacReply=15 };
#else
enum { Region=6, FirstEnd=11, MacReply=16 };
#endif

enum { Depth=20 };
static cmd_ctrl_node nodes[Depth];
static mlan_buffer packets[Depth];
static t_u8 data[Depth][WLAN_UPLD_SIZE];

static void setup(void)
{
    assert(!locks && !allocations);
    mlan_drvdbg=0;
    fill(&a,&a,0,sizeof(a));
    fill(&a,&station,0,sizeof(station));
    fail_at=lock_attempts=requests=failed_init=fail_memory=memory_attempts=0;
    a.pmoal_handle=&a;
    a.callbacks=(mlan_callbacks){
        .moal_get_hw_spec_complete=hardware,.moal_init_fw_complete=finished,
        .moal_malloc=reserve,.moal_mfree=release,.moal_init_lock=make_lock,.moal_free_lock=drop_lock,
        .moal_spin_lock=acquire,.moal_spin_unlock=release_lock,
        .moal_memset=fill,.moal_memcpy=copy,.moal_memcpy_ext=bounded,.moal_memmove=move_bytes,
        .moal_get_host_time_ns=stamp,.moal_get_system_time=wall,.moal_get_boot_ktime=boot_time,
        .moal_unaligned_access={read16,read32,write16,write32}
    };
    a.card_type=CARD_TYPE_PCIE8897;
    a.ops=mlan_pcie_ops;
    assert(wlan_get_pcie_device(&a)==MLAN_STATUS_SUCCESS);
#ifdef PROFILE_WORKER
    __builtin_memset(&secondary,0,sizeof(secondary));
    published=0;
    a.callbacks.moal_ioctl_complete=returned;
    // Adapter defaults installed before the hardware-spec callback.
    a.radio_on=RADIO_ON;
    a.ps_state=PS_STATE_AWAKE;
#endif
    a.priv_num=1;
    a.priv[0]=&station;
    station.adapter=&a;
    a.bss_attr[0].active=MTRUE;
    a.permanent_addr[0]=2;
    a.permanent_addr[5]=1;
    a.fw_cap_info=7u<<8;
    a.hw_status=WlanHardwareStatusInitializing;
#ifdef ORCHARD_STATION_DEFAULTS
    // Model registerCore's zeroed host and the actual mlan_register copy.
    mlan_device device={0};
    orchard_station_defaults(&device);
    assert(!device.indrstcfg);
    device.card_type=a.card_type;
    orchard_station_defaults(&device);
    a.init_para.indrstcfg=device.indrstcfg;
    assert(a.init_para.indrstcfg==0xffffffffU);
#else
    a.init_para.indrstcfg=0xffffffff;
#endif
    a.max_tx_buf_size=2048;
    // Model the already-running main worker. Its next pass would normally
    // take commands from the queue. No transport or register callbacks exist.
    a.mlan_processing=MTRUE;
    assert(wlan_init_lock_list(&a)==MLAN_STATUS_SUCCESS);
    assert(wlan_init_priv_lock_list(&a,0)==MLAN_STATUS_SUCCESS);
    for (unsigned i=0;i<Depth;++i) {
        packets[i]=(mlan_buffer){.pbuf=data[i]};
        nodes[i]=(cmd_ctrl_node){.pmbuf=&packets[i]};
        util_enqueue_list_tail(&a,&a.cmd_free_q,(mlan_linked_list *)&nodes[i],NULL,NULL);
    }
    lock_attempts=memory_attempts=0;
}

static void cleanup(void)
{
    for (unsigned i=a.priv_num;i>0;--i) {
        if (orchard_epoch(&a,i-1)&1) wlan_free_priv(a.priv[i-1]);
    }
    wlan_free_lock_list(&a);
    if (a.priv[1]) release(&a,(t_u8*)a.priv[1]);
    release(&a,(t_u8*)a.pcard_pcie);
    assert(!locks && !allocations);
}

static unsigned sending, released, timer;
static mlan_buffer response;
static t_u8 rx[WLAN_UPLD_SIZE];

static mlan_status timer_start(void *ctx,void *handle,t_u8 periodic,t_u32 ms)
{
    assert(ctx==&a && handle==&timer && !periodic && ms && !timer);
    timer=1;
    return MLAN_STATUS_SUCCESS;
}

static mlan_status timer_stop(void *ctx,void *handle)
{
    assert(ctx==&a && handle==&timer && timer);
    timer=0;
    return MLAN_STATUS_SUCCESS;
}

static mlan_status transport(mlan_private *p,t_u8 type,mlan_buffer *buf,mlan_tx_param *extra)
{
    assert(p && p==a.curr_cmd->priv && type==MLAN_TYPE_CMD && !extra && sending==released);
    assert(buf==a.curr_cmd->cmdbuf && !buf->data_offset && buf->data_len<=sizeof(rx));
    assert(read16(buf->pbuf+6)+PCIE_INTF_HEADER_LEN==buf->data_len);
    assert(read16(buf->pbuf+4)==a.curr_cmd->cmd_no);
    t_u16 tag=read16(buf->pbuf+8);
    assert(HostCmd_GET_BSS_TYPE(tag)==p->bss_type && !HostCmd_GET_BSS_NO(tag));
    write16(buf->pbuf,(t_u16)buf->data_len);
    write16(buf->pbuf+2,type);
    __builtin_memset(rx,0,sizeof(rx));
    __builtin_memcpy(rx,buf->pbuf,buf->data_len);
    write16(rx+4,a.curr_cmd->cmd_no|HostCmd_RET_BIT);
    response=(mlan_buffer){.pbuf=rx,.data_offset=PCIE_INTF_HEADER_LEN,
        .data_len=buf->data_len-PCIE_INTF_HEADER_LEN,.total_pcie_buf_len=sizeof(rx)};
    ++sending;
    return MLAN_STATUS_SUCCESS;
}

static mlan_status complete(mlan_adapter *adapter,mlan_buffer *r,mlan_status status)
{
    assert(adapter==&a && r==&response && status==MLAN_STATUS_SUCCESS && released+1==sending);
    ++released;
    return MLAN_STATUS_SUCCESS;
}

static void stopped(void)
{
    assert(failed_init==1 && a.hw_status==WlanHardwareStatusNotReady);
    assert(!a.curr_cmd && !timer && !wlan_is_cmd_pending(&a));
    assert(!(orchard_epoch(&a,0)&1) && !(orchard_epoch(&a,1)&1));
    assert(allocations==1+(a.priv[1]!=NULL));
}

#ifdef PROFILE_WORKER
// Feed the vendor-allocated ports directly into the pre-network worker,
// after both the last rate query and the WMM update queued by
// wlan_init_fw_complete have consumed the shared command response.
static void prepare_addresses(int distinct)
{
#if defined(ORCHARD_ROLE_SURVEY) && !defined(ORCHARD_LOCAL_ROLE)
    const unsigned count=3;
    assert(!orchard_role_live(&a) && orchard_role_history(&secondary,&a)==ORCHARD_ROLE_WAIT);
    assert(!orchard_secondary_assign(&secondary));
#else
    const unsigned count=distinct ? 3 : 5;
#endif
    assert(!published && !secondary.issued && secondary.armed && sending==MacReply+2u);
    for (unsigned i=0;i<count;++i) {
        assert(!published && !timer && !a.curr_cmd && !wlan_is_cmd_pending(&a));
        assert(orchard_secondary_worker(&a) && wlan_is_cmd_pending(&a));
        assert(wlan_exec_next_cmd(&a)==MLAN_STATUS_SUCCESS && a.curr_cmd && timer);
        assert(a.curr_cmd->cmd_no==HostCmd_CMD_802_11_MAC_ADDRESS && response.data_len==16);
        unsigned peer=i && i+1<count;
        assert(a.curr_cmd->priv==a.priv[peer]);
#if defined(ORCHARD_ROLE_SURVEY) && !defined(ORCHARD_LOCAL_ROLE)
        assert(!orchard_role_live(&a) && !orchard_secondary_assign(&secondary));
        assert(secondary.requests[i].action==MLAN_ACT_GET);
        {
#else
        if (!distinct && i==2) {
            assert(peer && read16(rx+12)==HostCmd_ACT_GEN_SET);
            const t_u8 expected[]={2,0,0,0,128,1};
            assert(!__builtin_memcmp(rx+14,expected,sizeof(expected)));
#if defined(ORCHARD_LOCAL_ROLE) || defined(ORCHARD_SLOT_REHEARSAL)
            HostCmd_DS_COMMAND scratch={0};
            mlan_ioctl_req forged=secondary.requests[2];
            assert(wlan_cmd_802_11_mac_address(a.priv[1],&scratch,HostCmd_ACT_GEN_SET,&forged)==MLAN_STATUS_FAILURE);
            t_u8 *address=(t_u8 *)&secondary.bodies[2].param.mac_addr;
            address[5]^=4;
            assert(wlan_cmd_802_11_mac_address(a.priv[1],&scratch,HostCmd_ACT_GEN_SET,
                                                &secondary.requests[2])==MLAN_STATUS_FAILURE);
            address[5]^=4;
#endif
        } else {
#endif
            assert(read16(rx+12)==HostCmd_ACT_GEN_GET);
            __builtin_memcpy(rx+14,a.priv[peer]->curr_addr,6);
        }
        a.curr_cmd->respbuf=&response;
        assert(wlan_process_cmdresp(&a)==MLAN_STATUS_SUCCESS && !timer && !a.curr_cmd);
        assert(!published && sending==released && !secondary.failed);
        assert(!__builtin_memcmp(station.curr_addr,a.permanent_addr,6));
    }
    assert(!orchard_secondary_worker(&a) && published==1 && sending==MacReply+2u+count);
    assert(!orchard_secondary_worker(&a) && published==1);
#ifdef ORCHARD_SLOT_REHEARSAL
    mlan_ioctl_req other=secondary.requests[1];
    assert(mlan_ioctl(&a,&other)==MLAN_STATUS_FAILURE && !a.curr_cmd);
    other.bss_index=255;
    assert(mlan_ioctl(&a,&other)==MLAN_STATUS_FAILURE && !a.curr_cmd);
    mlan_ds_bss same={.sub_command=MLAN_OID_BSS_MAC_ADDR};
    __builtin_memcpy(&same.param.mac_addr,secondary.local,6);
    other=secondary.requests[0];
    other.action=MLAN_ACT_SET;
    other.pbuf=(t_u8 *)&same;
    assert(mlan_ioctl(&a,&other)==MLAN_STATUS_FAILURE && !a.curr_cmd);
#endif
#ifdef ORCHARD_ROLE_SURVEY
    const unsigned result=distinct ? ORCHARD_ROLE_DISTINCT : ORCHARD_ROLE_SHARED;
#ifdef ORCHARD_LOCAL_ROLE
    assert(orchard_data_current(&a,a.priv[1],secondary.epoch) && secondary.issued==count);
    assert(!orchard_role_live(NULL));
    assert(!__builtin_memcmp(a.priv[1]->curr_addr,secondary.local,6));
    assert((secondary.requests[2].action==MLAN_ACT_SET)==!distinct);
    mlan_ds_bss collision={.sub_command=MLAN_OID_BSS_MAC_ADDR};
    __builtin_memcpy(&collision.param.mac_addr,secondary.local,6);
    mlan_ioctl_req primary=secondary.requests[0];
    primary.action=MLAN_ACT_SET;
    primary.pbuf=(t_u8 *)&collision;
    assert(mlan_ioctl(&a,&primary)==MLAN_STATUS_FAILURE && !a.curr_cmd);
    if (!distinct) {
        assert(secondary.requests[3].action==MLAN_ACT_GET && secondary.requests[3].bss_index==1);
        assert(secondary.requests[4].action==MLAN_ACT_GET && !secondary.requests[4].bss_index);
        secondary.completed=3;
        assert(!orchard_role_live(&a));
        secondary.completed=count;
        __builtin_memcpy(station.curr_addr,secondary.local,6);
        assert(!orchard_role_live(&a));
        __builtin_memcpy(station.curr_addr,secondary.original[0],6);
    }
#else
    assert(orchard_data_current(&a,a.priv[1],secondary.epoch)==distinct);
    assert(secondary.issued==3 && !secondary.requests[3].pbuf && !secondary.requests[4].pbuf);
#endif
    assert(orchard_role_live(&a) && orchard_role_history(&secondary,&a)==result);
    assert(orchard_role_history(&secondary,&station)==ORCHARD_ROLE_REJECTED);
    for (unsigned i=1;i<=MLAN_MAX_BSS_NUM;++i) {
        mlan_ioctl_req other=secondary.requests[1];
        other.bss_index=i;
        assert(mlan_ioctl(&a,&other)==MLAN_STATUS_FAILURE);
        mlan_buffer p={.bss_index=i};
        assert(mlan_send_packet(&a,&p)==MLAN_STATUS_FAILURE);
    }
    assert(!wlan_is_cmd_pending(&a) && !timer);
    a.priv[1]->curr_addr[3]^=1;
    assert(!orchard_role_live(&a));
    a.priv[1]->curr_addr[3]^=1;
    assert(orchard_role_live(&a));
    assert(orchard_host_secondary_return(&secondary,&a,&secondary.requests[1],MLAN_STATUS_SUCCESS));
    assert(!orchard_role_live(&a) && orchard_role_history(&secondary,&a)==ORCHARD_ROLE_REJECTED);
#else
    assert(orchard_data_current(&a,a.priv[1],secondary.epoch));
#endif
    a.pcard_pcie->cmdrsp_buf=NULL;
}
#endif

static void exchange(unsigned change,unsigned fault,int distinct)
{
    const t_u16 order[]={
        HostCmd_CMD_802_11_FW_WAKE_METHOD, HostCmd_CMD_RECONFIGURE_TX_BUFF, HostCmd_CMD_802_11_PS_MODE_ENH,
        HostCmd_CMD_802_11_SNMP_MIB,
#ifndef ORCHARD_PAIRED_ANTENNA
        HostCmd_CMD_802_11_RF_ANTENNA,
#endif
        HostCmd_CMD_CHAN_REGION_CFG,
        HostCmd_CMD_TX_RATE_CFG, HostCmd_CMD_802_11_RF_TX_POWER, HostCmd_CMD_AMSDU_AGGR_CTRL,
        HostCmd_CMD_MAC_CONTROL, HostCmd_CMD_802_11_TX_RATE_QUERY,
        HostCmd_CMD_TX_RATE_CFG, HostCmd_CMD_802_11_RF_TX_POWER, HostCmd_CMD_AMSDU_AGGR_CTRL,
        HostCmd_CMD_MAC_CONTROL, HostCmd_CMD_802_11_MAC_ADDRESS, HostCmd_CMD_802_11_TX_RATE_QUERY,
#ifdef PROFILE_WORKER
        HostCmd_CMD_WMM_PARAM_CONFIG,
#endif
    };
    sending=released=timer=0;
    a.callbacks.moal_start_timer=timer_start;
    a.callbacks.moal_stop_timer=timer_stop;
    a.pmlan_cmd_timer=&timer;
    a.ops.host_to_card=transport;
    a.ops.cmdrsp_complete=complete;
    while (wlan_is_cmd_pending(&a)) {
        assert(!a.curr_cmd && !timer && sending<Depth);
        assert(wlan_exec_next_cmd(&a)==MLAN_STATUS_SUCCESS);
        assert(a.curr_cmd && timer && sending==released+1);
        const unsigned index=a.curr_cmd->priv->bss_index;
        const t_u16 cmd=a.curr_cmd->cmd_no;
        assert(cmd!=HostCmd_CMD_INDEPENDENT_RESET_CFG);
        assert(sending<=NELEMENTS(order) && order[sending-1]==cmd);
        assert(index==(sending>FirstEnd && sending<=MacReply+1));
#ifdef PROFILE_WORKER
        assert(a.hw_status==(sending<=MacReply ? WlanHardwareStatusInitializing : WlanHardwareStatusReady));
#else
        assert(a.hw_status==(sending<=MacReply ? WlanHardwareStatusInitializing : WlanHardwareStatusInitdone));
#endif
        if (cmd==HostCmd_CMD_CHAN_REGION_CFG) {
            // Unknown empty TLV, no regulatory settings or real channel data.
            assert(!index && response.data_len==11);
            response.data_len+=4;
            write16(rx,response.data_len+4);
            write16(rx+6,response.data_len);
            write16(rx+14,0xfffe);
#ifdef ORCHARD_REGION_REVIEW
            if (fault>=30 && fault<=38) {
                response.data_len=fault==30 ? 8 : fault==31 ? 10 : fault==33 ? 9 : fault==34 ? 15 : 11;
                write16(rx,response.data_len+4);
                write16(rx+6,response.data_len);
                write16(rx+10,HostCmd_RESULT_NOT_SUPPORT);
                if (response.data_len==11) rx[14]=0;
                if (fault==35) rx[12]=1;
                if (fault==36) rx[14]=1;
                if (fault==37) rx[8]^=1;
                if (fault==38) a.curr_cmd->cmdbuf->pbuf[12]=1;
            }
#endif
        }
        if (cmd==HostCmd_CMD_802_11_MAC_ADDRESS) {
            assert(index==1 && !read16(rx+12));
            rx[14]=2; rx[19]=distinct ? 2 : 1;
        }
        if (change==sending) {
            assert(sending<=MacReply);
            if (fault<16) write16(rx+8,read16(rx+8)^(1u<<fault));
            else switch (fault) {
            case 16: rx[4]^=1; break;
            case 17: rx[5]^=0x80; break;
            case 18: rx[6]^=1; break;
            case 19: rx[10]=1; break;
            case 20: rx[2]^=1; break;
            case 21: rx[0]^=1; break;
            case 22: --response.data_len; break;
            case 23: response.total_pcie_buf_len=response.data_len+3; break;
            case 24: a.curr_cmd->orchard_cmd[1]+=2; break;
            case 25: a.curr_cmd->orchard_cmd[0]+=2; break;
            case 26: a.curr_cmd->cmd_flag|=CMD_F_CANCELED; break;
            case 27: a.curr_cmd->priv=a.priv[1-index]; break;
            case 28: assert(sending==MacReply); rx[14]=1; break;
            case 29: assert(sending==MacReply); rx[12]^=1; break;
#ifdef ORCHARD_REGION_REVIEW
            case 33: case 34: case 35: case 36: case 37: case 38: assert(sending==Region); break;
            case 39: write16(rx+10,HostCmd_RESULT_NOT_SUPPORT); break;
#endif
            default: assert(0);
            }
        }
        a.curr_cmd->respbuf=&response;
        mlan_status status=wlan_process_cmdresp(&a);
#ifdef ORCHARD_REGION_REVIEW
        if (sending==Region && !change && fault>=30) assert(a.orchard_start_note==(7u<<24|cmd));
        if (change==sending && fault>=33) {
            unsigned stage=fault==37 ? 5 : 9;
            assert(a.orchard_start_note==(stage<<24|cmd));
        }
#endif
        if (change==sending) {
            assert(status==MLAN_STATUS_FAILURE && released==sending);
            stopped();
            return;
        }
        assert(status==MLAN_STATUS_SUCCESS || status==MLAN_STATUS_PENDING);
        assert(!a.curr_cmd && !timer && sending==released);
#ifdef PROFILE_WORKER
        if (sending==MacReply) {
            assert(a.hw_status==WlanHardwareStatusInitdone && wlan_is_cmd_pending(&a));
            a.hw_status=WlanHardwareStatusReady;
            a.pcard_pcie->cmdrsp_buf=&response;
            assert(wlan_init_fw_complete(&a)==MLAN_STATUS_SUCCESS);
        }
        if (sending==MacReply || sending==MacReply+1) {
            assert(wlan_is_cmd_pending(&a));
            assert(!orchard_secondary_worker(&a) && !secondary.issued && !published);
        }
#endif
    }
    assert(!change && !failed_init && sending==NELEMENTS(order));
#ifdef PROFILE_WORKER
    assert(a.hw_status==WlanHardwareStatusReady);
#else
    assert(a.hw_status==WlanHardwareStatusInitdone);
#endif
}

static unsigned startup(unsigned change,unsigned fault,int distinct)
{
    setup();
    assert(wlan_get_hw_spec_complete(&a)==MLAN_STATUS_PENDING);
    assert(requests==1 && a.priv_num==2 && a.priv[1] && a.priv[0]==&station);
    t_u64 epochs[2];
    orchard_stamp(&a,epochs);
    assert(orchard_data_current(&a,&station,epochs));
    assert(orchard_current(&a,a.priv[1],epochs) && !orchard_data_current(&a,a.priv[1],epochs));
    assert(!__builtin_memcmp(station.curr_addr,a.priv[1]->curr_addr,6));
    assert(memory_attempts==3 && lock_attempts && orchard_port_locks(&a,1));
    exchange(change,fault,distinct);
    if (!change) {
        assert(orchard_data_current(&a,&station,epochs));
        assert(orchard_data_current(&a,a.priv[1],epochs)==distinct);
        assert(!__builtin_memcmp(station.curr_addr,a.permanent_addr,6));
#ifdef PROFILE_WORKER
        prepare_addresses(distinct);
#endif
    }
    cleanup();
    return lock_attempts;
}

static void check_profile(void)
{
    mlan_bss_tbl base={0};
    base.bss_attr[0].active=MTRUE;
    mlan_hw_info info={.fw_cap=7u<<8};
    const unsigned type=CARD_TYPE_PCIE8897;
    assert(!orchard_pair_profile(type,MLAN_STATUS_SUCCESS,&info,&base));
    const mlan_bss_tbl paired=base;
    assert(orchard_pair_profile(type,MLAN_STATUS_SUCCESS,&info,&base)==MLAN_STATUS_FAILURE);
    assert(!__builtin_memcmp(&paired,&base,sizeof(base)));
    base.bss_attr[1]=(mlan_bss_attr){0};
    assert(sizeof(base)==MLAN_MAX_BSS_NUM*6*sizeof(t_u32));
    for (unsigned i=0;i<sizeof(base)*8;++i) {
        mlan_bss_tbl table=base;
        ((t_u8 *)&table)[i>>3]^=1u<<(i&7);
        const mlan_bss_tbl saved=table;
        assert(orchard_pair_profile(type,MLAN_STATUS_SUCCESS,&info,&table)==MLAN_STATUS_FAILURE);
        assert(!__builtin_memcmp(&saved,&table,sizeof(table)));
    }
    assert(orchard_pair_profile(type,MLAN_STATUS_FAILURE,NULL,NULL)==MLAN_STATUS_FAILURE);
    assert(orchard_pair_profile(type,MLAN_STATUS_SUCCESS,NULL,&base)==MLAN_STATUS_FAILURE);
    assert(orchard_pair_profile(type,MLAN_STATUS_SUCCESS,&info,NULL)==MLAN_STATUS_FAILURE);
    assert(orchard_pair_profile(type+1,MLAN_STATUS_SUCCESS,&info,&base)==MLAN_STATUS_FAILURE);
    for (unsigned i=0;i<=33;++i) {
        setup();
        a.fw_cap_info=i==32 ? 0 : i==33 ? ~(t_u32)0 : 1u<<i;
        if (i>=8 && i<=10) {
            assert(wlan_get_hw_spec_complete(&a)==MLAN_STATUS_PENDING);
            assert(a.priv_num==2 && a.priv[1] && requests==1 && !failed_init);
            wlan_cancel_all_pending_cmd(&a,MTRUE);
        } else {
            assert(wlan_get_hw_spec_complete(&a)==MLAN_STATUS_FAILURE);
            assert(a.priv_num==1 && !a.priv[1] && requests==1 && !a.bss_attr[1].active);
            stopped();
        }
        cleanup();
    }
    printf("Paired BSS: %zu table mutations and 34 capability reports.\n",sizeof(base)*8);
}

#ifdef ORCHARD_STATION_DEFAULTS
// Compare the vendor's initial queues before the transport sees a command.
static void check_reset_delta(void)
{
    t_u32 old[Depth]={0};
    unsigned count=0, resets=0;
    for (unsigned pass=0;pass<2;++pass) {
        setup();
        if (!pass) a.init_para.indrstcfg=0;  // Proof's zeroed registration.
        assert(wlan_get_hw_spec_complete(&a)==MLAN_STATUS_PENDING);
        unsigned current=0;
        for (unsigned i=0;i<Depth;++i) {
            const t_u32 cmd=nodes[i].cmd_no;
            if (!cmd) continue;
            if (cmd==HostCmd_CMD_INDEPENDENT_RESET_CFG) {
                assert(!pass && cmd==0x0243);
                ++resets;
            } else if (!pass) {
                old[count++]=cmd;
            } else {
                assert(current<count && old[current]==cmd);
                ++current;
            }
        }
        assert(count==FirstEnd-1 && resets==1 && (!pass || current==count));
        wlan_cancel_all_pending_cmd(&a,MTRUE);
        cleanup();
    }
    printf("8897 startup: removed only 0x0243, %u other initial commands unchanged.\n",count);
}
#endif

int main(void)
{
    check_profile();
#ifdef ORCHARD_STATION_DEFAULTS
    check_reset_delta();
#endif
    const unsigned count=startup(0,0,0);
    assert(count==24 && startup(0,0,1)==count);
#ifdef ORCHARD_REGION_REVIEW
    for (unsigned fault=30;fault<=32;++fault)
        for (int distinct=0;distinct<=1;++distinct) assert(startup(0,fault,distinct)==count);
    for (unsigned fault=33;fault<=38;++fault) assert(startup(Region,fault,1)==count);
    for (unsigned cmd=1;cmd<=MacReply;++cmd) if (cmd!=Region) assert(startup(cmd,39,1)==count);
#endif
#ifdef ORCHARD_LOCAL_ROLE
    printf("Isolated local role: %u startup commands, 3 GETs or 4 GETs and 1 SET. No peer traffic.\n",MacReply+2u);
#elif defined(ORCHARD_ROLE_SURVEY)
    printf("Role survey: %u startup commands and three GETs for distinct and shared addresses; no address write.\n",MacReply+2u);
#elif defined(ORCHARD_HOST_MAILBOX)
    printf("Vendor startup: %u commands including WMM, then 3 or 5 address commands before publication.\n",MacReply+2u);
#endif
    for (unsigned i=1;i<=count+3;++i) {
        setup();
        if (i<=count) fail_at=i;
        else fail_memory=i-count;
        assert(wlan_get_hw_spec_complete(&a)==MLAN_STATUS_FAILURE);
        stopped();
        cleanup();
    }
    unsigned rejected=0;
    for (unsigned cmd=1;cmd<=MacReply;++cmd) {
        for (unsigned fault=0;fault<(cmd==MacReply ? 30u : 28u);++fault) {
            assert(startup(cmd,fault,1)==count);
            ++rejected;
        }
    }
    printf("Paired BSS: shared and distinct addresses; "
           "%u lock failures, 3 allocation failures and %u rejected replies. Simulated.\n",count,rejected);
    return 0;
}
