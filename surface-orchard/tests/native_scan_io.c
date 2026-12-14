// SPDX-License-Identifier: GPL-2.0-only
// Link the vendor's receive-side scan decoder and arena into the host
// fixture. No firmware, IOKit, files, sockets or packet submission.
#include <assert.h>
#include "mlan_scan.c"

static mlan_adapter adapter;
static mlan_private station;
static BSSDescriptor_t table[MRVDRV_MAX_BSSID_LIST];
static t_u8 arena[MAX_SCAN_BEACON_BUFFER];

static void *fill(void *ctx,void *dst,t_u8 value,t_u32 n) {
    assert(ctx==&station);
    return __builtin_memset(dst,value,n);
}
static void *copy(void *ctx,void *dst,const void *src,t_u32 n) {
    assert(ctx==&station);
    return __builtin_memcpy(dst,src,n);
}
static void *bounded(void *ctx,void *dst,const void *src,t_u32 n,t_u32 capacity) {
    assert(n<=capacity);
    return copy(ctx,dst,src,n);
}
static void *move(void *ctx,void *dst,const void *src,t_u32 n) {
    assert(ctx==&station);
    return __builtin_memmove(dst,src,n);
}
static t_s32 compare(void *ctx,const void *a,const void *b,t_u32 n) {
    assert(ctx==&station);
    return __builtin_memcmp(a,b,n);
}

void *scanReset(unsigned descriptorBytes,unsigned responseBytes) {
    assert(descriptorBytes==sizeof(BSSDescriptor_t) && responseBytes==sizeof(mlan_scan_resp));
    station.adapter=&adapter;
    adapter.priv[0]=&station;
    adapter.priv_num=1;
    adapter.pmoal_handle=&station;
    adapter.callbacks.moal_memset=fill;
    adapter.callbacks.moal_memcpy=copy;
    adapter.callbacks.moal_memcpy_ext=bounded;
    adapter.callbacks.moal_memmove=move;
    adapter.callbacks.moal_memcmp=compare;
    adapter.pscan_table=table;
    adapter.bcn_buf=arena;
    adapter.bcn_buf_size=sizeof(arena);
    assert(wlan_flush_scan_table(&adapter)==MLAN_STATUS_SUCCESS);
    return &adapter;
}

// MLAN's extended results receive channel and signal from a separate
// scan-info record; the older layout includes one RSSI byte inline.
void scanStore(unsigned index,unsigned channel,int dbm,int extended,
               const t_u8 *id,const t_u8 *body,unsigned n) {
    assert(index<=adapter.num_in_scan_table && index<MRVDRV_MAX_BSSID_LIST);
    assert(channel>=1 && channel<=165 && dbm<0 && dbm>=-127);
    t_u8 packet[2048]={0};
    const unsigned skip=extended?8:9;
    t_u32 len=skip+n;
    assert(n>=14 && n<=sizeof(packet)-skip);
    packet[0]=(t_u8)(len-2);
    packet[1]=(t_u8)((len-2)>>8);
    copy(&station,packet+2,id,6);
    if (!extended) packet[8]=(t_u8)-dbm;
    copy(&station,packet+skip,body,n);
    t_u8 *p=packet;
    BSSDescriptor_t desc={0};
    assert(wlan_interpret_bss_desc_with_ie(&adapter,&desc,&p,&len,extended)==MLAN_STATUS_SUCCESS);
    assert(!len && p==packet+skip+n && desc.pbeacon_buf==packet+skip && desc.beacon_buf_size==n);
    if (extended) {
        MrvlIEtypes_Bss_Scan_Info_t extra={0};
        extra.rssi=(t_s16)dbm;
        extra.channel=(t_u8)channel;
        desc.rssi=-(t_s32)(wlan_le16_to_cpu(extra.rssi));
#ifdef ORCHARD_CHANNEL
        orchard_scan_channel(&desc,channel>14 ? BAND_A : BAND_G,extra.channel);
    } else {
        ChanBandParamSet_t data={0};
        data.chan_number=(t_u8)channel;
        orchard_scan_channel(&desc,channel>14 ? BAND_A : BAND_G,data.chan_number);
#else
        if (!desc.channel) desc.channel=extra.channel;
#endif
    }
    assert(desc.rssi==-dbm && desc.channel==channel);
    desc.bss_band=radio_type_to_band(channel>14 ? BAND_5GHZ : BAND_2GHZ);
    if (index==adapter.num_in_scan_table) ++adapter.num_in_scan_table;
    wlan_ret_802_11_scan_store_beacon(&station,index,adapter.num_in_scan_table,&desc);
    assert(desc.pbeacon_buf && desc.pbeacon_buf!=packet+skip);
    table[index]=desc;
}

void scanRead(mlan_ioctl_req *request) {
    assert(request->req_id==MLAN_IOCTL_SCAN && request->action==MLAN_ACT_GET);
    assert(request->pbuf && request->buf_len==sizeof(mlan_ds_scan));
    mlan_ds_scan *scan=(mlan_ds_scan *)request->pbuf;
    assert(scan->sub_command==MLAN_OID_SCAN_NORMAL);
    mlan_scan_resp *out=&scan->param.scan_resp;
    out->pscan_table=(t_u8 *)adapter.pscan_table;
    out->num_in_scan_table=adapter.num_in_scan_table;
    out->age_in_secs=adapter.age_in_secs;
    out->pchan_stats=(t_u8 *)adapter.pchan_stats;
    out->num_in_chan_stats=adapter.idx_chan_stats;
    request->data_read_written=sizeof(*out)+MLAN_SUB_COMMAND_SIZE;
}
