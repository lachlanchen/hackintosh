// SPDX-License-Identifier: GPL-2.0-only
// Actual MLAN association response and station event handlers, in memory.
// No transport or key exchange. The host receives the vendor callbacks.
#include <stdlib.h>
#include "native_start_io.c"
#include "mlan_wmm.h"

extern void stationEvent(mlan_event *);
static unsigned allocated,locks,events,releases;
static mlan_status time_ns(t_u64 *ns) {
    *ns=5000000000ull;
    return MLAN_STATUS_SUCCESS;
}
static mlan_status boot_time(void *ctx,t_u64 *ns) {
    assert(ctx);
    return time_ns(ns);
}
static mlan_status wall_time(void *ctx,t_u32 *s,t_u32 *us) {
    assert(ctx);
    *s=5;
    *us=0;
    return MLAN_STATUS_SUCCESS;
}
static mlan_status reserve_bytes(void *ctx,t_u32 n,t_u32 flags,t_u8 **out) {
    assert(ctx && n && out && !(flags&~(MLAN_MEM_FLAG_ATOMIC|MLAN_MEM_FLAG_DIRTY)));
    *out=calloc(1,n);
    assert(*out);
    ++allocated;
    return MLAN_STATUS_SUCCESS;
}
static mlan_status free_bytes(void *ctx,t_u8 *ptr) {
    assert(ctx && ptr && allocated);
    --allocated;
    free(ptr);
    return MLAN_STATUS_SUCCESS;
}
static mlan_status lock_new(void *ctx,void **out) {
    assert(ctx && out && !*out);
    *out=calloc(1,1);
    assert(*out);
    ++locks;
    return MLAN_STATUS_SUCCESS;
}
static mlan_status lock_free(void *ctx,void *lock) {
    assert(ctx && lock && locks && !*(t_u8 *)lock);
    --locks;
    free(lock);
    return MLAN_STATUS_SUCCESS;
}
static mlan_status take(void *ctx,void *lock) {
    assert(ctx && lock && !*(t_u8 *)lock);
    *(t_u8 *)lock=1;
    return MLAN_STATUS_SUCCESS;
}
static mlan_status drop(void *ctx,void *lock) {
    assert(ctx && lock && *(t_u8 *)lock);
    *(t_u8 *)lock=0;
    return MLAN_STATUS_SUCCESS;
}
static mlan_status forward(void *ctx,mlan_event *event) {
    assert(ctx && event && !event->bss_index);
    if (event->event_id==MLAN_EVENT_ID_DRV_CONNECTED) ++events;
    if (event->event_id==MLAN_EVENT_ID_FW_PORT_RELEASE) ++releases;
    stationEvent(event);
    return MLAN_STATUS_SUCCESS;
}

void stationInit(void *adapter) {
    static const mlan_pcie_card_reg reg={0};
    static mlan_pcie_card card={.reg=&reg};
    static const mlan_card_info info={0};
    mlan_adapter *a=adapter;
    mlan_private *p=a->priv[0];
    assert(!allocated && !locks && !p->media_connected);
    assert(!key.station && !key.expected);
    key.station=p;
    events=releases=0;
    a->card_type=CARD_TYPE_PCIE8897;
    a->pcard_pcie=&card;
    a->pcard_info=&info;
    a->hw_status=WlanHardwareStatusReady;
    a->ps_state=PS_STATE_AWAKE;
    a->radio_on=MTRUE;
    a->ops.intf_header_len=PCIE_INTF_HEADER_LEN;
    p->ops.process_txpd=wlan_ops_sta_process_txpd;
    p->frame_type=MLAN_DATA_FRAME_TYPE_ETH_II;
    a->callbacks.moal_malloc=reserve_bytes;
    a->callbacks.moal_mfree=free_bytes;
    a->callbacks.moal_init_lock=lock_new;
    a->callbacks.moal_free_lock=lock_free;
    a->callbacks.moal_spin_lock=take;
    a->callbacks.moal_spin_unlock=drop;
    a->callbacks.moal_recv_event=forward;
    a->callbacks.moal_get_host_time_ns=time_ns;
    a->callbacks.moal_get_boot_ktime=boot_time;
    a->callbacks.moal_get_system_time=wall_time;
    assert(wlan_init_lock_list(a)==MLAN_STATUS_SUCCESS);
    assert(wlan_init_priv_lock_list(a,0)==MLAN_STATUS_SUCCESS);
    wlan_wmm_init(a);
    wlan_init_wmm_param(a);
    assert(wlan_init_priv(p)==MLAN_STATUS_SUCCESS);
    const t_u8 addr[]={2,0,0,0,0,1};
    __builtin_memcpy(p->curr_addr,addr,sizeof(addr));
}

void stationResponse(void *adapter,mlan_ioctl_req *req,int secure) {
    mlan_adapter *a=adapter;
    mlan_private *p=a->priv[0];
    assert(allocated && locks && p->pattempted_bss_desc && p->port_ctrl_mode && !p->port_open);
    assert(key.station==p && key.sets==(unsigned)secure && key.queries==p->ewpa_query && !key.expected);
    // The command-building fixture uses a bounded rates buffer.
    a->callbacks.moal_malloc=reserve_bytes;
    a->callbacks.moal_mfree=free_bytes;
    HostCmd_DS_COMMAND reply={0};
    reply.command=HostCmd_CMD_802_11_ASSOCIATE|HostCmd_RET_BIT;
    reply.size=S_DS_GEN+sizeof(IEEEtypes_AssocRsp_t);
    IEEEtypes_AssocRsp_t *params=(IEEEtypes_AssocRsp_t *)&reply.params;
    params->a_id=0xc001;
    assert(wlan_ret_802_11_associate(p,&reply,req)==MLAN_STATUS_SUCCESS);
    assert(events==1 && !releases && p->media_connected && !req->status_code);
    assert(p->port_open==!secure && a->scan_block==secure);
}

void stationRelease(void *adapter) {
    mlan_adapter *a=adapter;
    mlan_private *p=a->priv[0];
    assert(events==1 && !releases && !p->port_open && a->scan_block);
    t_u32 cause=EVENT_PORT_RELEASE;
    mlan_buffer evt={.pbuf=(t_u8 *)&cause,.data_len=sizeof(cause)};
    a->pmlan_buffer_event=&evt;
    a->event_cause=cause;
    assert(wlan_ops_sta_process_event(p)==MLAN_STATUS_SUCCESS);
    a->pmlan_buffer_event=MNULL;
    assert(!evt.status_code && releases==1 && !a->scan_block && p->port_open);
}

// Stop at the PCIe boundary: inspect TxPD and return ownership later.
extern void hostSend(t_u8 *,unsigned);
extern void hostSent(mlan_buffer *);
static t_u8 frame[1514];
static unsigned size;
static mlan_buffer *pending;
static mlan_status submit_frame(mlan_private *p,t_u8 type,mlan_buffer *m,mlan_tx_param *params) {
    assert(!pending && p->media_connected && p->port_open && type==MLAN_TYPE_DATA && params);
    assert(!m->bss_index && m->buf_type==MLAN_BUF_TYPE_DATA && !m->status_code);
    assert(p->intf_hr_len==PCIE_INTF_HEADER_LEN && m->data_len>=p->intf_hr_len+Tx_PD_SIZEOF(p->adapter));
    const TxPD *d=(const TxPD *)(m->pbuf+m->data_offset+p->intf_hr_len);
    assert(!d->bss_num && d->bss_type==MLAN_BSS_TYPE_STA && d->tx_pkt_length==size);
    assert(d->tx_pkt_offset>=Tx_PD_SIZEOF(p->adapter) && p->intf_hr_len+d->tx_pkt_offset+size==m->data_len);
    assert(!__builtin_memcmp((const t_u8 *)d+d->tx_pkt_offset,frame,size));
    pending=m;
    return MLAN_STATUS_PENDING;
}

static mlan_status sent(void *ctx,mlan_buffer *m,mlan_status rc) {
    assert(ctx && m && m==pending && !m->status_code && rc==MLAN_STATUS_SUCCESS);
    pending=NULL;
    hostSent(m);
    return MLAN_STATUS_SUCCESS;
}

static unsigned delivered,returned;
static void hist(void *ctx,t_u32 bss,t_u16 rate,t_s8 snr,t_s8 nf,t_u8 antenna) {
    (void)rate; (void)snr; (void)nf; (void)antenna;
    assert(ctx && !bss);
}
static mlan_status receive(void *ctx,mlan_buffer *m) {
    assert(ctx && !m->bss_index && !delivered && !returned);
    assert(m->data_len==size && !__builtin_memcmp(m->pbuf+m->data_offset,frame,size));
    ++delivered;
    return MLAN_STATUS_SUCCESS;
}
static mlan_status return_rx(mlan_adapter *a,mlan_buffer *m,mlan_status rc) {
    assert(a && m && !returned);
    if (delivered) assert(rc==MLAN_STATUS_SUCCESS && !m->status_code);
    else assert(rc==MLAN_STATUS_FAILURE && m->status_code==MLAN_ERROR_PKT_SIZE_INVALID);
    ++returned;
    return MLAN_STATUS_SUCCESS;
}

extern void hostFlush(void);
static mlan_status quiet_ring(mlan_adapter *a,t_u8 type) {
    assert(type==RX_DATA && !a->rx_pkts_queued);
    return MLAN_STATUS_SUCCESS;
}

// A timer expired with one real record behind a sequence gap. No new
// hardware data is available. The worker must still deliver the record.
static void flush_gap(mlan_adapter *a,mlan_buffer *packet) {
    mlan_private *p=a->priv[0];
    void *slots[4]={NULL,packet,NULL,NULL};
    RxReorderTbl table={.start_win=41,.win_size=4,.rx_reorder_ptr=slots,.flush_data=MTRUE};
    assert(!a->rx_pkts_queued && !a->flush_data && !a->mlan_rx_processing);
    a->ops.process_int_status=quiet_ring;
    util_enqueue_list_tail(a->pmoal_handle,&p->rx_reorder_tbl_ptr,(pmlan_linked_list)&table,
                           a->callbacks.moal_spin_lock,a->callbacks.moal_spin_unlock);
    a->flush_data=MTRUE;
    hostFlush();
#ifndef ORCHARD_SESSION
    // Reproduce the old stall, then explicitly drain before teardown.
    assert(!delivered && !returned && slots[1]==packet && a->flush_data && table.flush_data);
    assert(mlan_rx_process(a,MNULL)==MLAN_STATUS_SUCCESS);
#endif
    assert(delivered==1 && returned==1 && !a->flush_data && !table.flush_data);
    assert(!slots[1] && table.start_win==43 && !a->rx_pkts_queued);
    hostFlush();
    assert(delivered==1 && returned==1);
    assert(util_dequeue_list(a->pmoal_handle,&p->rx_reorder_tbl_ptr,
                             a->callbacks.moal_spin_lock,a->callbacks.moal_spin_unlock)==
           (pmlan_linked_list)&table);
}

// Both a direct Ethernet II frame and the firmware's LLC/SNAP encoding
// must reach the host as the same bytes, exactly once.
static void inject(mlan_adapter *a,int snap,int truncated,int deferred) {
    union { RxPD rx; t_u8 bytes[sizeof(RxPD)+8+sizeof(frame)]; } record={0};
    RxPD *d=&record.rx;
    d->rx_pkt_offset=Rx_PD_SIZEOF(a);
    d->rx_pkt_length=size+(snap ? 8 : 0);
    t_u8 *payload=record.bytes+d->rx_pkt_offset;
    if (snap) {
        __builtin_memcpy(payload,frame,12);
        payload[12]=(size-6)>>8;
        payload[13]=(size-6)&255;
        payload[14]=payload[15]=0xaa;
        payload[16]=3;
        __builtin_memcpy(payload+20,frame+12,size-12);
    } else __builtin_memcpy(payload,frame,size);
    mlan_buffer m={.buf_type=MLAN_BUF_TYPE_DATA,.pbuf=record.bytes,
                   .data_len=d->rx_pkt_offset+d->rx_pkt_length-truncated};
    delivered=returned=0;
    if (deferred) {
        assert(!truncated);
        flush_gap(a,&m);
        return;
    }
    const mlan_status rc=wlan_ops_sta_process_rx_packet(a,&m);
    assert(rc==(truncated ? MLAN_STATUS_FAILURE : MLAN_STATUS_SUCCESS));
    assert(returned==1 && delivered==!truncated);
}

void stationTraffic(void *adapter,unsigned channel) {
    mlan_adapter *a=adapter;
    mlan_private *p=a->priv[0];
    assert(p->curr_bss_params.bss_descriptor.channel==channel && a->dfsr_channel==channel);
    a->ops.host_to_card=submit_frame;
    a->ops.data_complete=return_rx;
    a->callbacks.moal_send_packet_complete=sent;
    a->callbacks.moal_hist_data_add=hist;
    a->callbacks.moal_recv_packet=receive;
    const unsigned sizes[]={60,342,1514};
    for (unsigned i=0;i<3;++i) {
        const int arp=(i==0);
        size=sizes[i];
        for (unsigned j=0;j<size;++j) frame[j]=(t_u8)(j+i);
        if (arp) __builtin_memset(frame,255,6);
        else __builtin_memcpy(frame,p->curr_bss_params.bss_descriptor.mac_address,6);
        __builtin_memcpy(frame+6,p->curr_addr,6);
        frame[12]=8;
        frame[13]=arp ? 6 : 0;
        assert(!pending && wlan_bypass_tx_list_empty(a) && wlan_wmm_lists_empty(a));
        hostSend(frame,size);
        assert(!pending && !!wlan_bypass_tx_list_empty(a)==!arp && !!wlan_wmm_lists_empty(a)==arp);
        if (arp) wlan_process_bypass_tx(a);
        else wlan_wmm_process_tx(a);
        assert(pending && wlan_bypass_tx_list_empty(a) && wlan_wmm_lists_empty(a));
        assert(wlan_write_data_complete(a,pending,MLAN_STATUS_SUCCESS)==MLAN_STATUS_SUCCESS && !pending);
        if (!arp) __builtin_memcpy(frame,p->curr_addr,6);
        __builtin_memcpy(frame+6,p->curr_bss_params.bss_descriptor.mac_address,6);
        for (int snap=0;snap<2;++snap) {
            inject(a,snap,0,0);
            inject(a,snap,1,0);
            inject(a,snap,0,1);
        }
    }
}

void stationLeave(void *adapter,mlan_ioctl_req *req) {
    mlan_adapter *a=adapter;
    mlan_private *p=a->priv[0];
    assert(req->req_id==MLAN_IOCTL_BSS && req->action==MLAN_ACT_SET && !req->bss_index);
    assert(((mlan_ds_bss *)req->pbuf)->sub_command==MLAN_OID_BSS_STOP);
    assert(p==key.station && !key.expected && p->port_open && p->media_connected);
    assert(events==1 && !pending && wlan_bypass_tx_list_empty(a) && wlan_wmm_lists_empty(a));
    // The firmware is simulated. Keep the actual vendor disconnect state
    // and all host objects alive for the next scan and BSS_START.
    wlan_reset_connect_state(p,MTRUE);
    assert(!p->port_open && !p->media_connected && !p->sec_info.ewpa_enabled && !p->wpa_ie_len);
    assert(!a->scan_block && !p->tx_pause && !a->tx_lock_flag);
    events=releases=key.sets=key.queries=0;
}

#ifdef ORCHARD_RECOVERY
void stationReject(void *adapter,mlan_ioctl_req *request,unsigned capability,unsigned status,unsigned aid) {
    mlan_adapter *a=adapter;
    mlan_private *p=a->priv[0];
    assert(allocated && locks && p->pattempted_bss_desc && !p->port_open && !events);
    a->callbacks.moal_malloc=reserve_bytes;
    a->callbacks.moal_mfree=free_bytes;
    HostCmd_DS_COMMAND reply={0};
    reply.command=HostCmd_CMD_802_11_ASSOCIATE|HostCmd_RET_BIT;
    reply.size=S_DS_GEN+sizeof(IEEEtypes_AssocRsp_t);
    t_u16 fields[]={(t_u16)capability,(t_u16)status,(t_u16)aid};
    __builtin_memcpy(&reply.params,fields,sizeof(fields));
    assert(wlan_ret_802_11_associate(p,&reply,request)==MLAN_STATUS_FAILURE);
    assert(!p->media_connected && !p->port_open && !events && !releases && request->status_code);
    wlan_free_priv(p);
    wlan_free_lock_list(a);
    assert(!allocated && !locks);
    __builtin_memset(&key,0,sizeof(key));
    __builtin_memset(p,0,sizeof(*p));
    __builtin_memset(a,0,sizeof(*a));
}
#endif

void stationDone(void *adapter) {
    mlan_adapter *a=adapter;
    mlan_private *p=a->priv[0];
    assert(p->port_open && p->media_connected);
    wlan_free_priv(p);
    wlan_free_lock_list(a);
    assert(!allocated && !locks);
    __builtin_memset(&key,0,sizeof(key));
    __builtin_memset(p,0,sizeof(*p));
    __builtin_memset(a,0,sizeof(*a));
}
