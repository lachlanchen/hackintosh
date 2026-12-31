// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerSchedule.h"
#include "PeerManagement.h"

/* Reflected IEEE CRC-32. Only for the bounded, FCS-retaining form.
 * The kernel overlay must not import a host checksum library. */
static inline t_u32 orchard_frame_crc(t_u32 state,const t_u8 *bytes,unsigned n)
{
    for (unsigned i=0;i<n;++i) {
        state^=bytes[i];
        for (unsigned j=0;j<8;++j) state=(state>>1)^((0u-(state&1u))&0xedb88320u);
    }
    return state;
}

/* Narrow receive profile: one complete broadcast PSF or MIF. NXP includes
 * addr4 storage even on three-address frames. Never interpret the two
 * sender timestamps at bytes 8..15 as a local receive-time measurement.
 * Return the body size excluding the checksum, or zero on rejection. */
static inline unsigned orchard_aw_action(const wlan_mgmt_pkt *frame,unsigned length,
                                        const orchard_peer_binding *link,t_u8 flags)
{
    static const t_u8 broadcast[]={255,255,255,255,255,255};
    static const t_u8 cluster[]={0,0x25,0,0xff,0x94,0x73};
    static const t_u8 action[]={0x7f,0,0x17,0xf2,8,0x10};
    /* Firmware bit 0x40 is positive FCS evidence, inverted by NXP at
     * radiotap export. Bit 0x10 identifies four bytes included in both
     * the descriptor and the body length. Never infer a trailer. */
    const unsigned tail=flags==0x50 ? 4 : 0;
    if (!frame || !link || (flags!=0x40 && !tail) ||
        length<=sizeof(*frame)+OrchardMgmtAction+tail ||
        length>sizeof(*frame)+OrchardMgmtAction+OrchardMgmtFields+tail ||
        wlan_le16_to_cpu(frame->frm_len)!=length-sizeof(*frame) ||
        wlan_le16_to_cpu(frame->wlan_header.frm_ctl)!=0xd0 ||
        (wlan_le16_to_cpu(frame->wlan_header.seq_ctl)&15) ||
        __builtin_memcmp(frame->wlan_header.addr1,broadcast,6) ||
        __builtin_memcmp(frame->wlan_header.addr2,link->remote,6) ||
        __builtin_memcmp(frame->wlan_header.addr3,cluster,6)) return 0;
    const t_u8 *body=(const t_u8 *)frame+sizeof(*frame);
    if (__builtin_memcmp(body,action,sizeof(action)) || (body[6]!=0 && body[6]!=3) || body[7])
        return 0;
    const unsigned bytes=length-sizeof(*frame)-tail;
    if (tail) {
        _Static_assert(__builtin_offsetof(wlan_802_11_header,addr4)==OrchardMgmtHeader,
                       "Unexpected management header");
        const t_u32 start=orchard_frame_crc(0xffffffffu,(const t_u8 *)&frame->wlan_header,OrchardMgmtHeader);
        const t_u32 expected=~orchard_frame_crc(start,body,bytes);
        for (unsigned i=0;i<4;++i) if (body[bytes+i]!=(t_u8)(expected>>(8*i))) return 0;
    }
    return bytes;
}

/* Keep both the reported instant and every possible first MPDU bit
 * inside the two independent latches. Never translate a clock origin.
 * Only the action path knows the on-air length, channel and rate. */
static inline int orchard_aw_stamp(const RxPD *r,const t_u8 *extra,unsigned channel,
                                   unsigned body,orchard_rx_stamp *out)
{
    _Static_assert(sizeof(radiotap_timestamp)==12,"Unexpected Marvell timestamp");
    if (!r || !extra || !out || body<=OrchardMgmtAction ||
        body>OrchardMgmtAction+OrchardMgmtFields) return 0;
    const t_u8 *wire=extra+__builtin_offsetof(rxpd_extra_info,timestamp);
    const unsigned position=wire[10]>>4;
    if (!position) return orchard_rx_timestamp(wire,12,out);

    /* Require explicit full-rate OFDM without competing MCS,
     * VHT or HE metadata. The channel and FCS were checked on entry. */
#ifdef ORCHARD_RX_ERP
#if !defined(ORCHARD_RX_EVIDENCE) || !defined(ORCHARD_HOME_36)
#error "ERP reception requires the isolated discovery build"
#endif
    const int erp=channel==6;
#else
    const int erp=0;
#endif
    if (position>3 || (!erp && !orchard_home_lower(channel) && channel!=149) || r->rate_info ||
        r->rx_rate<5 || r->rx_rate>12 ||
        orchard_aw16(extra+__builtin_offsetof(rxpd_extra_info,channel_flags))!=(erp ? 0x00c0 : 0x0140)) return 0;
    for (unsigned i=__builtin_offsetof(rxpd_extra_info,mcs_known);
         i<__builtin_offsetof(rxpd_extra_info,timestamp);++i) if (extra[i]) return 0;
    t_u8 value[12];
    __builtin_memcpy(value,wire,sizeof(value));
    value[10]&=15;
    orchard_rx_stamp s={0};
    if (!orchard_rx_timestamp(value,sizeof(value),&s)) return 0;
    if (position==1) {
        /* PLCP start: 16 us preamble, 4 us SIGNAL, one whole DATA
         * symbol for SERVICE and the first bit, plus one us guard. */
        if (s.late_ns>~(t_u64)0-25000) return 0;
        s.late_ns+=25000;
    } else {
        /* PPDU end or MPDU end: require a positively verified on-air
         * length. Include the tail and padding even for the latter. */
        if (extra[__builtin_offsetof(rxpd_extra_info,flags)]!=0x50) return 0;
        static const t_u8 mbps[]={6,9,12,18,24,36,48,54};
        const unsigned dbps=4*mbps[r->rx_rate-5];
        const unsigned bits=16+8*(OrchardMgmtHeader+body+4)+6;
        /* A 2.4 GHz ERP-OFDM PPDU can include a six us signal
         * extension. Enclose it even for an MPDU-end sample. No SIFS. */
        const unsigned margin=4000*((bits+dbps-1)/dbps)+1000+(erp ? 6000 : 0);
        if (s.early_ns<=margin) {
            if (!s.period_ns) return 0;
            s.early_ns+=s.period_ns;
            s.late_ns+=s.period_ns;
        }
        s.early_ns-=margin;
    }
    if (s.late_ns-s.early_ns>1000000) return 0;
    *out=s;
    return 1;
}

/* Only an independently authorized peer management buffer on the same
 * channel, before MLAN strips the descriptor. Do not enable monitor mode
 * or broaden the normal data-port filter to collect timing information. */
static inline unsigned orchard_rx_evidence(const mlan_adapter *a,const mlan_buffer *p,t_u32 capacity,
                                          const orchard_peer_binding *link,orchard_rx_stamp *out)
{
    if (!p || !out || !p->pbuf || p->buf_type || p->pparent || p->flags || p->bss_index!=1 ||
        p->status_code || p->orchard_rx_seen || p->orchard_rx_revision ||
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
        r->flags!=flags || wlan_le16_to_cpu(r->rx_pkt_type)!=PKT_TYPE_MGMT_FRAME ||
        ((info & RXPD_CHAN_MASK)>>5)!=link->channel ||
        (info & 15)!=(link->channel==6 ? BAND_2GHZ : BAND_5GHZ) ||
        offset<base+extra || len<=sizeof(wlan_mgmt_pkt) || offset+len!=p->data_len ||
        raw[base+__builtin_offsetof(rxpd_extra_info,plcp_crc_failed)]) return 0;
    const wlan_mgmt_pkt *frame=(const wlan_mgmt_pkt *)(raw+offset);
    const unsigned bytes=orchard_aw_action(frame,len,link,raw[base+__builtin_offsetof(rxpd_extra_info,flags)]);
    if (!bytes || !orchard_aw_stamp(r,raw+base,link->channel,bytes,out)) return 0;
    return bytes;
}

/* The maximum bracket is strictly shorter than either permitted period.
 * Select the first lower edge after the left latch, never the nearest
 * edge. Check relative distances before adding to a large device clock. */
static inline int orchard_rx_extend(orchard_rx_stamp *stamp,const orchard_rx_latch *a,
                                     const orchard_rx_latch *b)
{
    if (!stamp || !a || !b || !a->device_ns || b->device_ns<=a->device_ns ||
        b->device_ns-a->device_ns>131072000 || !stamp->early_ns ||
        stamp->late_ns<=stamp->early_ns || stamp->late_ns-stamp->early_ns>1000000 ||
        a->period_ns!=stamp->period_ns || b->period_ns!=a->period_ns ||
        a->clock_generation!=b->clock_generation) return 0;
    const t_u64 period=stamp->period_ns, lower=a->device_ns, span=b->device_ns-lower;
    if (!period) return lower<stamp->early_ns && stamp->late_ns<b->device_ns;
    const t_u64 ns=(t_u64)1<<32;
    if (!a->clock_generation || (period!=ns && period!=ns*1000) || stamp->early_ns>period) return 0;
    const t_u64 width=stamp->late_ns-stamp->early_ns, phase=lower%period;
    const t_u64 delta=stamp->early_ns>phase ? stamp->early_ns-phase : period-phase+stamp->early_ns;
    if (delta>=span || width>=span-delta) return 0;
    *stamp=(orchard_rx_stamp){lower+delta,lower+delta+width,0};
    return 1;
}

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
        !orchard_rx_extend(&stamp,a,b) ||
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

/* A future cross-timestamp may arrive after MLAN has already returned
 * this packet to the ring. Retain only decoded fields in an initially
 * empty, owner-serialized slot. No pointers into packet memory survive. */
static inline unsigned orchard_aw_take(orchard_aw_pending *slot,const mlan_adapter *a,
        const mlan_buffer *p,t_u32 capacity,const orchard_peer_binding *link)
{
    orchard_aw_pending next={0};
    if (!slot || slot->stamp.early_ns) return 0;
    const unsigned body=orchard_rx_evidence(a,p,capacity,link,&next.stamp);
    if (!body) return 0;
    const t_u8 *raw=p->pbuf+p->data_offset;
    const RxPD *r=(const RxPD *)raw;
    const unsigned ies=wlan_le16_to_cpu(r->rx_pkt_offset)+sizeof(wlan_mgmt_pkt)+OrchardMgmtAction;
    /* Only after evidence() confirmed the band, exact channel and sender.
     * A nonzero rate_info cannot supply unambiguous legacy OFDM proof. */
    const t_u8 rate=r->rate_info==0 ? r->rx_rate : 0;
    if (!orchard_aw_decode_rate(raw+ies,body-OrchardMgmtAction,link->channel,rate,
#ifdef ORCHARD_PEER_EMBEDDED
            raw+ies-8,
#endif
            &next.timing) ||
#ifdef ORCHARD_PEER_EMBEDDED
        (next.timing.form && !orchard_aw_direct_source(&next.timing,link)) ||
#endif
        !orchard_aw_interior(&next.timing)) return 0;
    next.binding=*link;
    __builtin_memcpy(next.station,a->priv[0]->curr_addr,6);
    __builtin_memcpy(next.ap,a->priv[0]->curr_bss_params.bss_descriptor.mac_address,6);
    __builtin_memcpy(next.country,a->country_code,sizeof(next.country));
    *slot=next;
    return body;
}

/* A confirmation attempt consumes the sample, including on failure.
 * Caller holds the same owner lock as association and policy changes. */
static inline int orchard_aw_confirm(orchard_aw_observation *out,orchard_aw_pending *slot,
        const mlan_adapter *a,const orchard_peer_binding *link,const orchard_rx_latch *first,
        const orchard_rx_latch *second,t_u32 ppm)
{
    if (!slot || !slot->stamp.early_ns) return 0;
    const orchard_aw_pending saved=*slot;
    *slot=(orchard_aw_pending){0};
    t_u64 early,late;
    if (!out || !orchard_neighbor(a,link) || a->card_type!=CARD_TYPE_PCIE8897 || a->enable_net_mon ||
        !orchard_aw_same_peer(&saved.binding,link) ||
        __builtin_memcmp(saved.station,a->priv[0]->curr_addr,6) ||
        __builtin_memcmp(saved.ap,a->priv[0]->curr_bss_params.bss_descriptor.mac_address,6) ||
        __builtin_memcmp(saved.country,a->country_code,sizeof(saved.country)) ||
        !orchard_rx_bounds(saved.stamp,first,second,link,ppm,&early,&late) ||
        late>second->last_us || !orchard_aw_finish(out,a,link,&saved.timing,early,late)) return 0;
    out->confirmed=second->last_us;
    return 1;
}
