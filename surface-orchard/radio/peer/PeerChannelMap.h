// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerCommand.h"
#include "PeerSecondaryHost.h"
#if !defined(ORCHARD_PEER_POLICY) || !defined(ORCHARD_CHANNEL_MAP) || !defined(PCIE8897)
#error "Channel events require the paired PCIe station"
#endif

// EVENT_MULTI_CHAN_INFO, before wlan_process_event clears the BSS fields.
// A map is a firmware assignment, not evidence of airtime or permission
// to transmit. For PCIE8897 there are exactly two nonvirtual BSS ports.
enum {
    ORCHARD_MAP_STOPPED=1, ORCHARD_MAP_SPLIT=2, ORCHARD_MAP_DISCOVERY=4,
    ORCHARD_MAP_UNKNOWN=8, ORCHARD_MAP_STALE=16
};

typedef struct {
    t_u8 station,peer;
    t_u32 station_us,peer_us;
} orchard_channel_map;

static inline t_u32 orchard_map_u32(const t_u8 *p)
{
    return orchard_read16(p) | ((t_u32)orchard_read16(p+2)<<16);
}

static inline int orchard_map_band(t_u8 band,t_u8 ch)
{
    // Do not interpret 6 GHz or convert a centre frequency to a primary.
    return (ch>=1 && ch<=14 && (band&3)==BAND_2GHZ) ||
           (ch>=36 && ch<=165 && (band&3)==BAND_5GHZ &&
            ((ch<=64 && !(ch%4)) || (ch>=100 && ch<=144 && !(ch%4)) ||
             (ch>=149 && !((ch-149)%4))));
}

static inline unsigned orchard_map_decode(const t_u8 *bytes,t_u32 len,t_u32 cause,
                                          t_u32 home,orchard_channel_map *out)
{
    _Static_assert(sizeof(MrvlIEtypes_multi_chan_info_t)==6 &&
        sizeof(MrvlIEtypes_multi_chan_group_info_t)==18 &&
        __builtin_offsetof(MrvlIEtypes_multi_chan_group_info_t,chan_band_info)==6 &&
        __builtin_offsetof(MrvlIEtypes_multi_chan_group_info_t,channel_time)==8 &&
        __builtin_offsetof(MrvlIEtypes_multi_chan_group_info_t,num_intf)==17 &&
        __builtin_offsetof(MrvlIEtypes_multi_chan_group_info_t,bss_type_numlist)==18 &&
        MLAN_BSS_TYPE_STA==0 && MLAN_BSS_TYPE_WIFIDIRECT==2 &&
        EVENT_MULTI_CHAN_INFO==0x6a && MLAN_EVENT_HEADER_LEN==8 &&
        PCIE_INTF_HEADER_LEN==4, "Unexpected MLAN channel event ABI");
    if (!out) return ORCHARD_MAP_UNKNOWN;
    *out=(orchard_channel_map){0};
    enum { header=MLAN_EVENT_HEADER_LEN+sizeof(MrvlIEtypes_multi_chan_info_t),
           group=sizeof(MrvlIEtypes_multi_chan_group_info_t)+1 };
    if (!bytes || (len!=header && len!=header+2*group) ||
        (cause!=EVENT_MULTI_CHAN_INFO &&
         cause!=((MLAN_BSS_TYPE_WIFIDIRECT<<24)|EVENT_MULTI_CHAN_INFO)) ||
        orchard_read16(bytes)!=len || orchard_read16(bytes+2)!=MLAN_TYPE_EVENT ||
        orchard_map_u32(bytes+4)!=cause || orchard_read16(bytes+8)!=TLV_TYPE_MULTI_CHAN_INFO ||
        orchard_read16(bytes+10)!=len-12) return ORCHARD_MAP_UNKNOWN;
    const t_u16 status=orchard_read16(bytes+12);
    if (!status && len==header) return ORCHARD_MAP_STOPPED;
    if (status!=1 || len!=header+2*group) return ORCHARD_MAP_UNKNOWN;
    const t_u8 *roles[2]={MNULL,MNULL};
    for (unsigned i=0;i<2;++i) {
        const t_u8 *g=bytes+header+i*group;
        if (orchard_read16(g)!=TLV_TYPE_MULTI_CHAN_GROUP_INFO_TLV_ID ||
            orchard_read16(g+2)!=group-4 || orchard_map_u32(g+12) || g[17]!=1 ||
            (g[18]!=0 && g[18]!=(MLAN_BSS_TYPE_WIFIDIRECT<<4)) ||
            !orchard_map_band(g[6],g[7])) return ORCHARD_MAP_UNKNOWN;
        const unsigned port=g[18]!=0;
        if (roles[port]) return ORCHARD_MAP_UNKNOWN;
        roles[port]=g;
    }
    const t_u8 *sta=roles[0],*peer=roles[1];
    if (!sta || !peer || sta[4]==peer[4] || sta[7]==peer[7]) return ORCHARD_MAP_UNKNOWN;
    if (sta[7]!=home) return ORCHARD_MAP_STALE;
    out->station=sta[7];
    out->peer=peer[7];
    out->station_us=orchard_map_u32(sta+8);
    out->peer_us=orchard_map_u32(peer+8);
    // Only an explicit 20 MHz discovery band and channel count. Do not
    // infer a dwell duration from the firmware's maximum-channel times.
    return (peer[7]==6 || peer[7]==44 || peer[7]==149) && !(peer[6]&~3u) ?
        ORCHARD_MAP_DISCOVERY : ORCHARD_MAP_SPLIT;
}

// Use only the PCIe-owned extent. The host allocated the headroom and
// total size when it made the event ring. No bytes are copied or retained.
static inline unsigned orchard_map_event(const mlan_adapter *a,const mlan_buffer *b,t_u32 cause)
{
    if (!a || !b || b!=a->pmlan_buffer_event || a->event_cause!=cause || !b->pbuf ||
        b->data_offset<PCIE_INTF_HEADER_LEN || b->data_offset>b->total_pcie_buf_len ||
        b->data_len>MAX_EVENT_SIZE-PCIE_INTF_HEADER_LEN ||
        b->data_len>b->total_pcie_buf_len-b->data_offset || b->status_code)
        return ORCHARD_MAP_UNKNOWN;
    const orchard_secondary *s=__atomic_load_n(&a->orchard_secondary_owner,__ATOMIC_ACQUIRE);
    const mlan_private *sta=a->priv[0];
    if (a->mlan_processing!=MTRUE || a->card_type!=CARD_TYPE_PCIE8897 ||
        a->hw_status!=WlanHardwareStatusReady || a->radio_on!=MTRUE ||
        a->ps_state!=PS_STATE_AWAKE || a->hs_activated || a->scan_processing ||
        a->surprise_removed || a->pending_clean || a->priv_num!=2 ||
        !orchard_port(a,sta,0) || !orchard_port(a,a->priv[1],1) ||
        orchard_channel_hint(s,a)!=ORCHARD_BIT_SET || s->host!=a->pmoal_handle ||
        !orchard_same_association(a,b->orchard_association) ||
        !orchard_data_current(a,a->priv[1],b->orchard_rx) ||
        !orchard_data_current(a,a->priv[1],s->epoch) ||
        __builtin_memcmp(s->local,a->priv[1]->curr_addr,sizeof(s->local)) ||
        sta->media_connected!=MTRUE || sta->port_open!=MTRUE ||
        sta->bss_mode!=MLAN_BSS_MODE_INFRA || a->priv[1]->media_connected)
        return ORCHARD_MAP_STALE;
    orchard_channel_map m;
    const t_u8 *header=b->pbuf+(b->data_offset-PCIE_INTF_HEADER_LEN);
    const t_u32 home=sta->curr_bss_params.bss_descriptor.channel;
    const unsigned state=orchard_map_decode(header,b->data_len+PCIE_INTF_HEADER_LEN,cause,home,&m);
    if (home!=sta->curr_bss_params.bss_descriptor.channel ||
        !orchard_same_association(a,b->orchard_association) ||
        !orchard_data_current(a,a->priv[1],b->orchard_rx) ||
        __atomic_load_n(&a->orchard_secondary_owner,__ATOMIC_ACQUIRE)!=s ||
        orchard_channel_hint(s,a)!=ORCHARD_BIT_SET) return ORCHARD_MAP_STALE;
    return state;
}

static inline void orchard_map_history(mlan_adapter *a,const mlan_buffer *b,t_u32 cause)
{
    if ((cause&EVENT_ID_MASK)!=EVENT_MULTI_CHAN_INFO) return;
    const t_u32 seen=orchard_map_event(a,b,cause);
    __atomic_fetch_or(&a->orchard_policy.map_history,seen,__ATOMIC_RELEASE);
}
