// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerSchedule.h"

/* Optional 8897 RX evidence, not a request for extra headers. The base
 * ToA/ToD pair and a PCIe dequeue time cannot serve as a TSF. The caller
 * owns the buffer and has already validated its peer action and TLV span. */
typedef struct {
    t_u64 early_ns, late_ns;
} orchard_rx_stamp;

static inline int orchard_rx_timestamp(const t_u8 *raw, unsigned bytes, orchard_rx_stamp *out)
{
    if (!raw || !out || bytes!=12 || sizeof(radiotap_timestamp)!=12 ||
        raw[11]!=2 || (raw[10]!=1 && raw[10]!=2)) return 0;
    /* First bit of MPDU, 64-bit counter, reported accuracy, us or ns.
     * Read wire bytes rather than relying on packed C bit-field layout. */
    t_u64 tick=0;
    for (unsigned i=0;i<8;++i) tick|=(t_u64)raw[i]<<(8*i);
    const t_u64 error=orchard_aw16(raw+8), scale=raw[10]==1 ? 1000 : 1;
    const t_u64 limit=~(t_u64)0/scale;
    if (!error || tick<=error || tick>=limit-error) return 0;
    const t_u64 early=(tick-error)*scale, late=(tick+error+1)*scale;
    if (late-early>1000000) return 0;
    *out=(orchard_rx_stamp){early,late};
    return 1;
}

/* Only an independently authorized peer management buffer on the same
 * channel, before MLAN strips the descriptor. Do not enable monitor mode
 * or broaden the normal data-port filter to collect timing information. */
static inline int orchard_rx_evidence(const mlan_adapter *a, const mlan_buffer *p, t_u32 capacity,
                                      const orchard_peer_binding *link, orchard_rx_stamp *out)
{
    if (!p || !out || !p->pbuf || p->buf_type || p->pparent || p->flags || p->bss_index!=1 ||
        !orchard_neighbor(a,link) || a->card_type!=CARD_TYPE_PCIE8897 || a->enable_net_mon ||
        !orchard_clock_connected(a->priv[0]) ||
        a->priv[0]->curr_bss_params.bss_descriptor.channel!=link->channel ||
        !orchard_current(a,a->priv[1],p->orchard_rx) || p->orchard_association!=link->association ||
        p->data_offset>capacity || p->data_len>capacity-p->data_offset ||
        a->rx_buf_size<PCIE_INTF_HEADER_LEN || p->data_len>a->rx_buf_size-PCIE_INTF_HEADER_LEN)
        return 0;
    const unsigned base=Rx_PD_SIZEOF(a), extra=sizeof(rxpd_extra_info);
    if (p->data_len<base+extra) return 0;
    const t_u8 *raw=p->pbuf+p->data_offset;
    const RxPD *r=(const RxPD *)raw;
    const unsigned offset=wlan_le16_to_cpu(r->rx_pkt_offset), len=wlan_le16_to_cpu(r->rx_pkt_length);
    const unsigned flags=RXPD_FLAG_EXTRA_HEADER|RXPD_FLAG_RADIOTAP_HEADER_EXTRA;
    const t_u32 info=wlan_le32_to_cpu(r->rx_info);
    if (r->bss_type!=MLAN_BSS_TYPE_WIFIDIRECT || r->bss_num ||
        (r->flags & ~RXPD_FLAG_UCAST_PKT)!=flags || wlan_le16_to_cpu(r->rx_pkt_type)!=PKT_TYPE_MGMT_FRAME ||
        ((info & RXPD_CHAN_MASK)>>5)!=link->channel ||
        (info & 15)!=(link->channel==6 ? BAND_2GHZ : BAND_5GHZ) ||
        offset<base+extra || len<=sizeof(wlan_mgmt_pkt) || offset+len!=p->data_len ||
        raw[base+__builtin_offsetof(rxpd_extra_info,plcp_crc_failed)]) return 0;
    const wlan_mgmt_pkt *frame=(const wlan_mgmt_pkt *)(raw+offset);
    if (wlan_le16_to_cpu(frame->frm_len)!=len-sizeof(*frame) ||
        wlan_le16_to_cpu(frame->wlan_header.frm_ctl)!=0xd0 ||
        __builtin_memcmp(frame->wlan_header.addr2,link->remote,6)) return 0;
    return orchard_rx_timestamp(raw+base+__builtin_offsetof(rxpd_extra_info,timestamp),
                                sizeof(radiotap_timestamp),out);
}

/* A hardware owner must independently prove two cross-timestamps from
 * this association. RX accuracy alone does not imply station-clock time.
 * Never construct these latches from packet contents or callback times. */
typedef struct {
    orchard_peer_binding binding;
    t_u64 device_ns, first_us, last_us;
} orchard_rx_latch;

static inline t_u64 orchard_rx_lower(t_u64 span, t_u32 ppm)
{
    return span*(1000000u-ppm)/1000000000u;
}
static inline t_u64 orchard_rx_upper(t_u64 span, t_u32 ppm)
{
    return (span*(1000000u+ppm)+999999999u)/1000000000u;
}

static inline int orchard_rx_bounds(orchard_rx_stamp stamp, const orchard_rx_latch *a,
                                    const orchard_rx_latch *b, const orchard_peer_binding *link,
                                    t_u32 ppm, t_u64 *early, t_u64 *late)
{
    if (!a || !b || !link || !early || !late || early==late || !ppm || ppm>1000 ||
        !orchard_aw_same_peer(&a->binding,link) || !orchard_aw_same_peer(&b->binding,link) ||
        !a->device_ns || a->device_ns>=stamp.early_ns || stamp.early_ns>=stamp.late_ns ||
        stamp.late_ns>=b->device_ns || b->device_ns-a->device_ns>131072000 ||
        !a->first_us || a->first_us>a->last_us || a->last_us>=b->first_us ||
        b->first_us>b->last_us || b->last_us>~(t_u64)0-262144) return 0;

    const t_u64 lo1=a->first_us+orchard_rx_lower(stamp.early_ns-a->device_ns,ppm);
    const t_u64 hi1=a->last_us+orchard_rx_upper(stamp.late_ns-a->device_ns,ppm);
    const t_u64 near=orchard_rx_lower(b->device_ns-stamp.late_ns,ppm);
    const t_u64 far=orchard_rx_upper(b->device_ns-stamp.early_ns,ppm);
    if (far>=b->first_us) return 0;
    const t_u64 lo2=b->first_us-far, hi2=b->last_us-near;
    const t_u64 lo=lo1<lo2 ? lo1 : lo2, hi=hi1>hi2 ? hi1 : hi2;
    if (lo1>hi2 || lo2>hi1 || hi-lo>1000) return 0;
    *early=lo;
    *late=hi;
    return 1;
}

/* Existing owner supplies the validated subrange, not a second packet. */
static inline int orchard_aw_receive_time(orchard_aw_observation *out, const mlan_adapter *a,
         const mlan_buffer *p, t_u32 capacity, const orchard_peer_binding *link,
         unsigned ie_offset, unsigned ie_bytes, const orchard_rx_latch *first,
         const orchard_rx_latch *second, t_u32 ppm)
{
    orchard_rx_stamp stamp;
    t_u64 early,late;
    if (!out || !orchard_rx_evidence(a,p,capacity,link,&stamp) ||
        !orchard_rx_bounds(stamp,first,second,link,ppm,&early,&late)) return 0;
    const t_u8 *raw=p->pbuf+p->data_offset;
    const RxPD *r=(const RxPD *)raw;
    const unsigned body=wlan_le16_to_cpu(r->rx_pkt_offset)+sizeof(wlan_mgmt_pkt);
    if (ie_offset<body || ie_offset>=p->data_len || ie_bytes!=p->data_len-ie_offset) return 0;
    if (late>second->last_us ||
        !orchard_aw_note(out,a,link,link->remote,raw+ie_offset,ie_bytes,early,late)) return 0;
    out->confirmed=second->last_us;
    return 1;
}
