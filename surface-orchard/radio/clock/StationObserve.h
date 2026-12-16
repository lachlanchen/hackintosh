// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "StationClock.h"
#include "ReceiptStamp.h"

/* A one-shot capability check, not a peer transport. Observe only the
 * descriptor of ordinary already-received station data. Never change the
 * packet filter or retain addresses, channel numbers or timing values. */
enum {
    ORCHARD_RX_LAYOUT, ORCHARD_RX_PLAIN, ORCHARD_RX_PAIR, ORCHARD_RX_PARTIAL,
    ORCHARD_RX_INVALID, ORCHARD_RX_NARROW, ORCHARD_RX_WIDE, ORCHARD_RX_BINS
};
#define ORCHARD_RX_CLOSED ((t_u64)1<<63)

static inline unsigned orchard_rx_kind(const t_u8 *raw,t_u32 bytes,unsigned base)
{
    if (!raw || (base!=40 && base!=48) || bytes<8 || bytes>65535) return ORCHARD_RX_LAYOUT;
    const RxPD *r=(const RxPD *)raw;
    const unsigned offset=wlan_le16_to_cpu(r->rx_pkt_offset);
    const unsigned length=wlan_le16_to_cpu(r->rx_pkt_length);
    if (r->bss_type!=MLAN_BSS_TYPE_STA || r->bss_num || r->rx_pkt_type ||
        offset<base || length<14 || offset+length!=bytes) return ORCHARD_RX_LAYOUT;
    const unsigned flags=r->flags & ~RXPD_FLAG_UCAST_PKT;
    if (!flags) {
        const unsigned i=__builtin_offsetof(RxPD,toa_tod_tstamps);
        for (unsigned j=0;j<8;++j) if (raw[i+j]) return ORCHARD_RX_PAIR;
        return ORCHARD_RX_PLAIN;
    }
    if (flags!=(RXPD_FLAG_EXTRA_HEADER|RXPD_FLAG_RADIOTAP_HEADER_EXTRA) ||
        offset<base+sizeof(rxpd_extra_info)) return ORCHARD_RX_PARTIAL;
    orchard_rx_stamp stamp;
    if (raw[base+__builtin_offsetof(rxpd_extra_info,plcp_crc_failed)] ||
        !orchard_rx_timestamp(raw+base+__builtin_offsetof(rxpd_extra_info,timestamp),
                              sizeof(radiotap_timestamp),&stamp)) return ORCHARD_RX_INVALID;
    return stamp.period_ns ? ORCHARD_RX_NARROW : ORCHARD_RX_WIDE;
}

static __attribute__((noinline)) void orchard_rx_observe(mlan_adapter *a,mlan_buffer *p,t_u16 type)
{
    if (type!=MLAN_TYPE_DATA || a->card_type!=CARD_TYPE_PCIE8897 || a->priv_num!=1 ||
        a->enable_net_mon || a->tp_state_on ||
        !a->callbacks.orchard_rx_owner || !a->callbacks.moal_get_boot_ktime ||
        !p || !p->pbuf || p->pparent || p->status_code || p->data_offset<PCIE_INTF_HEADER_LEN ||
        a->rx_buf_size<PCIE_INTF_HEADER_LEN || p->data_len>a->rx_buf_size-PCIE_INTF_HEADER_LEN)
        return;
    t_u32 generation=0;
    orchard_tsf_trial *t=a->callbacks.orchard_rx_owner(a->pmoal_handle,&generation);
    if (!t || orchard_tsf_phase(t)<ORCHARD_TSF_READY || !generation || generation!=t->generation ||
        !t->armed) return;
    t_u64 bins=__atomic_load_n(&t->observations,__ATOMIC_ACQUIRE),now=0;
    if (bins&ORCHARD_RX_CLOSED) return;
    if (a->callbacks.moal_get_boot_ktime(a->pmoal_handle,&now)!=MLAN_STATUS_SUCCESS ||
        now<t->armed || now-t->armed>=2000000000ULL) {
        __atomic_fetch_or(&t->observations,ORCHARD_RX_CLOSED,__ATOMIC_RELEASE);
        return;
    }
    const unsigned kind=orchard_rx_kind(p->pbuf+p->data_offset,p->data_len,Rx_PD_SIZEOF(a));
    unsigned count=0;
    for (unsigned i=0;i<ORCHARD_RX_BINS;++i) count+=(bins>>(8*i))&255;
    if (count>=128 || kind>=ORCHARD_RX_BINS ||
        a->callbacks.orchard_rx_owner(a->pmoal_handle,&generation)!=t || generation!=t->generation) return;
    t_u64 updated=bins+((t_u64)1<<(8*kind));
    if (count==127) updated|=ORCHARD_RX_CLOSED;
    /* Never wait, retry or affect station delivery on a concurrent close. */
    __atomic_compare_exchange_n(&t->observations,&bins,updated,0,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
}
