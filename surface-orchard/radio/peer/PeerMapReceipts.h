// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#if !defined(ORCHARD_CHANNEL_MAP) || !defined(ORCHARD_PEER_POLICY)
#error "Only for the paired channel observer"
#endif
#include "PeerPolicyHost.h"
#include "PeerQueue.h"
#include "ReceiptStamp.h"
#ifdef ORCHARD_HOME_RECEIPTS
#include "PeerMailbox.h"
#endif

// One sample after a confirmed GET. The 7 low bytes hold independent
// counters. No frame, timestamp, channel or device identity is exported.
enum {
    ORCHARD_MAP_PLAIN, ORCHARD_MAP_BASE_PAIR, ORCHARD_MAP_PARTIAL,
    ORCHARD_MAP_INVALID, ORCHARD_MAP_NARROW, ORCHARD_MAP_WIDE, ORCHARD_MAP_OTHER,
    ORCHARD_MAP_BINS
};
#define ORCHARD_MAP_ARMED ((t_u64)1<<56)
#define ORCHARD_MAP_DONE ((t_u64)2<<56)
#define ORCHARD_MAP_ABORT ((t_u64)4<<56)

static inline int orchard_map_sample_live(const mlan_adapter *a,t_u64 at)
{
    const orchard_policy_query *q=&a->orchard_policy;
    if (!q->sample_start || at<q->sample_start || q->owner!=a ||
        !orchard_same_association(a,q->association) ||
        q->epoch[0]!=orchard_epoch(a,0) || q->epoch[1]!=orchard_epoch(a,1)) return -1;
    return at-q->sample_start<2000000000ULL;
}

static inline int orchard_map_window(mlan_adapter *a,t_u64 *bins)
{
    orchard_policy_query *q=&a->orchard_policy;
    *bins=__atomic_load_n(&q->receipts,__ATOMIC_ACQUIRE);
    if (!(*bins&ORCHARD_MAP_ARMED) || (*bins&ORCHARD_MAP_DONE)) return 0;
    t_u64 now=0;
    const int active=orchard_clock_now(a,&now) ? orchard_map_sample_live(a,now) : -1;
    if (active==1) return 1;
    const t_u64 end=ORCHARD_MAP_DONE|(active<0 ? ORCHARD_MAP_ABORT : 0);
    __atomic_fetch_or(&q->receipts,end,__ATOMIC_RELEASE);
    return 0;
}

static inline void orchard_map_turn(mlan_adapter *a)
{
    t_u64 bins=0;
    orchard_map_window(a,&bins);
}

// Return BINS for a different BSS or a non-data receipt. Only inspect
// complete station RX descriptors at the original PCIe boundary.
static inline unsigned orchard_map_kind(const t_u8 *raw,t_u32 bytes,unsigned base,t_u32 home)
{
    if (!raw || (base!=40 && base!=48) || bytes<base || bytes>65535) return ORCHARD_MAP_BINS;
    const RxPD *r=(const RxPD *)raw;
    if (r->bss_type!=MLAN_BSS_TYPE_STA || r->bss_num || r->rx_pkt_type) return ORCHARD_MAP_BINS;
    const t_u32 info=wlan_le32_to_cpu(r->rx_info);
    const unsigned offset=wlan_le16_to_cpu(r->rx_pkt_offset);
    const unsigned length=wlan_le16_to_cpu(r->rx_pkt_length);
    if (!home || home>165 || ((info&RXPD_CHAN_MASK)>>5)!=home ||
        (info&15)!=(home<=14 ? BAND_2GHZ : BAND_5GHZ) ||
        offset<base || length<14 || offset+length!=bytes) return ORCHARD_MAP_OTHER;
    const unsigned flags=r->flags&~RXPD_FLAG_UCAST_PKT;
    if (!flags) {
        if (offset!=base) return ORCHARD_MAP_OTHER;
        const unsigned first=__builtin_offsetof(RxPD,toa_tod_tstamps);
        if (first+8>base) return ORCHARD_MAP_OTHER;
        for (unsigned j=0;j<8;++j) if (raw[first+j]) return ORCHARD_MAP_BASE_PAIR;
        return ORCHARD_MAP_PLAIN;
    }
    if (flags!=(RXPD_FLAG_EXTRA_HEADER|RXPD_FLAG_RADIOTAP_HEADER_EXTRA) ||
        offset!=base+sizeof(rxpd_extra_info)) return ORCHARD_MAP_PARTIAL;
    orchard_rx_stamp stamp;
    if (raw[base+__builtin_offsetof(rxpd_extra_info,plcp_crc_failed)] ||
        !orchard_rx_timestamp(raw+base+__builtin_offsetof(rxpd_extra_info,timestamp),
                              sizeof(radiotap_timestamp),&stamp)) return ORCHARD_MAP_INVALID;
    return stamp.period_ns ? ORCHARD_MAP_NARROW : ORCHARD_MAP_WIDE;
}

#ifdef ORCHARD_HOME_RECEIPTS
/* PCIe completion, never a clock witness. Keep one presence bit per
 * descriptor kind on either side of the first timed action. Only use
 * the immutable registration and release-published state; a concurrent
 * transition wins. No reader can submit work or hold the RX buffer. */
static __attribute__((noinline)) void orchard_home_receipt(mlan_adapter *a,const mlan_buffer *p)
{
    orchard_probe *owner=__atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE);
    if (!owner) return;
    orchard_prediction *s=&owner->prediction;
    t_u32 history=__atomic_load_n(&s->home,__ATOMIC_ACQUIRE);
    if (!(history&OrchardHomeOpened)) return;
    const int after=(history&OrchardHomeTimed)!=0;
    const t_u32 phase=after ? OrchardPredictReceived : OrchardPredictListening;
    const orchard_peer_registration *r=&owner->result;
    if (__atomic_load_n(&s->target.phase,__ATOMIC_ACQUIRE)!=phase ||
        __atomic_load_n(&s->filter.phase,__ATOMIC_ACQUIRE)!=OrchardActionOpen ||
        !owner->original || r->adapter!=(uintptr_t)a || !owner->token || r->probe!=owner->token ||
        a->card_type!=CARD_TYPE_PCIE8897 || a->priv_num!=2 || a->enable_net_mon || a->tp_state_on ||
        !p || !p->pbuf || p->pparent || p->status_code || p->data_offset<PCIE_INTF_HEADER_LEN ||
        p->data_offset>p->total_pcie_buf_len || p->data_len>p->total_pcie_buf_len-p->data_offset ||
        a->rx_buf_size!=MLAN_RX_DATA_BUF_SIZE_4K || p->data_len>a->rx_buf_size-PCIE_INTF_HEADER_LEN ||
        p->total_pcie_buf_len!=a->rx_buf_size+DMA_ALIGNMENT+MLAN_RX_HEADER_LEN ||
        p->orchard_association!=r->association || p->orchard_rx[0]!=r->epoch[0] ||
        p->orchard_rx[1]!=r->epoch[1] || !orchard_home_primary(r->channel)) return;
    const t_u8 *raw=p->pbuf+p->data_offset;
    const unsigned kind=orchard_map_kind(raw,p->data_len,Rx_PD_SIZEOF(a),r->channel);
    if (kind>=ORCHARD_MAP_BINS) return;
    const t_u32 bit=1u<<((after ? 16 : 8)+kind);
    if (history&bit) return;
    if (kind==ORCHARD_MAP_NARROW || kind==ORCHARD_MAP_WIDE) {
        const RxPD *rx=(const RxPD *)raw;
        if (!(rx->flags&RXPD_FLAG_UCAST_PKT) ||
            __builtin_memcmp(raw+wlan_le16_to_cpu(rx->rx_pkt_offset),r->local[0],6)) return;
    }
    t_u64 now=0;
    if (!orchard_clock_now(a,&now) || now<r->sampled_ns || now-r->requested_ns>=100000000 ||
        !orchard_same_association(a,r->association) ||
        orchard_epoch(a,0)!=r->epoch[0] || orchard_epoch(a,1)!=r->epoch[1] ||
        __atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE)!=owner ||
        __atomic_load_n(&owner->box.cancelled,__ATOMIC_ACQUIRE) ||
        __atomic_load_n(&owner->original->box.cancelled,__ATOMIC_ACQUIRE) ||
        __atomic_load_n(&s->target.phase,__ATOMIC_ACQUIRE)!=phase ||
        __atomic_load_n(&s->filter.phase,__ATOMIC_ACQUIRE)!=OrchardActionOpen) return;
    __atomic_compare_exchange_n(&s->home,&history,history|bit,0,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
}
#endif

static inline __attribute__((noinline)) void orchard_map_receive(mlan_adapter *a,const mlan_buffer *p,t_u16 type)
{
    t_u64 bins=0;
#ifdef ORCHARD_HOME_RECEIPTS
    if (a && type==MLAN_TYPE_DATA) orchard_home_receipt(a,p);
#endif
    if (!a || type!=MLAN_TYPE_DATA || !orchard_map_window(a,&bins)) return;
    orchard_policy_query *q=&a->orchard_policy;
    if (a->card_type!=CARD_TYPE_PCIE8897 || a->enable_net_mon || a->tp_state_on || a->priv_num!=2 ||
        !p || !p->pbuf || p->pparent || p->status_code || p->data_offset<PCIE_INTF_HEADER_LEN ||
        p->data_offset>p->total_pcie_buf_len || p->data_len>p->total_pcie_buf_len-p->data_offset ||
        a->rx_buf_size<PCIE_INTF_HEADER_LEN || p->data_len>a->rx_buf_size-PCIE_INTF_HEADER_LEN ||
        p->orchard_association!=q->association ||
        p->orchard_rx[0]!=q->epoch[0] || p->orchard_rx[1]!=q->epoch[1]) return;
    const unsigned kind=orchard_map_kind(p->pbuf+p->data_offset,p->data_len,Rx_PD_SIZEOF(a),q->channel);
    if (kind>=ORCHARD_MAP_BINS) return;
    unsigned count=0;
    for (unsigned i=0;i<ORCHARD_MAP_BINS;++i) count+=(unsigned)(bins>>(8*i))&255;
    if (count>=128 || !orchard_same_association(a,q->association) ||
        q->epoch[0]!=orchard_epoch(a,0) || q->epoch[1]!=orchard_epoch(a,1)) return;
    const t_u64 update=(bins+((t_u64)1<<(8*kind))) | (count==127 ? ORCHARD_MAP_DONE : 0);
    // A competing writer or deadline wins. Do not spin in RX.
    __atomic_compare_exchange_n(&q->receipts,&bins,update,0,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
}
