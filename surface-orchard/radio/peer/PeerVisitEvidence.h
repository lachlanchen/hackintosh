// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerVisitWire.h"
#include "PeerPolicy.h"
#include "PeerArrival.h"
#include "PeerMapReceipts.h"

/* An authorized peer is an input. No address may be learned from the
 * packet being checked. The two device latches must be independently
 * bracketed in the worker's continuous clock, never the station TSF. */
typedef struct orchard_visit_evidence {
    mlan_adapter *owner;
    t_ptr token;
    orchard_cross_event first,last;
    orchard_rx_stamp received;
    t_u64 copied_ns;
    t_u32 ppm;
    t_u16 announced;
    t_u8 country[COUNTRY_CODE_LEN], returning;
} orchard_visit_evidence;

/* Passive hint for the 20 MHz station. A class-128 entry, a centre
 * frequency or an adjacent channel is not evidence of this primary. */
static inline t_u16 orchard_visit_home_mask(const t_u8 sequence[32],t_u32 home)
{
    unsigned band=0;
    if (home>=1 && home<=13) band=81;
    if (home>=36 && home<=48 && !(home%4)) band=115;
    if (!band) return 0;
    t_u16 candidates=0;
    for (unsigned i=0;i<16;++i)
        if (sequence[2*i]==home && sequence[2*i+1]==band)
            candidates|=(t_u16)(1u<<i);
    return candidates;
}

static inline int orchard_visit_listening(mlan_adapter *a,const orchard_peer_binding *link,t_ptr token,
                                          unsigned returning)
{
    if (!a || !token || returning>1 || !orchard_visit_quiet(a) ||
        a->remain_on_channel!=(returning ? MFALSE : MTRUE) || a->enable_net_mon || a->tp_state_on ||
        !orchard_neighbor(a,link)) return 0;
    const orchard_policy_query *q=&a->orchard_policy;
    const orchard_visit_wire *w=&q->visit;
    return w->token==token && !w->expired && w->home==q->channel && w->channel==link->channel &&
        w->dispatched[returning] && (returning ? orchard_policy_current(q,a) && orchard_commands_drained(a,MTRUE)
                                             : !w->submitted[1]) &&
        !__builtin_memcmp(q->epoch,link->epoch,sizeof(q->epoch)) &&
        q->association==link->association && __builtin_memcmp(q->ap,link->remote,6) &&
        __atomic_load_n(&w->cell[returning].phase,__ATOMIC_ACQUIRE)==ORCHARD_VISIT_DRAINED;
}

static inline int orchard_visit_frame(orchard_visit_evidence *s,mlan_adapter *a,
        const mlan_buffer *p,t_u32 capacity,const orchard_cross_event *prior,unsigned returning)
{
    if (!s || s->owner || !a || !p || !prior || !prior->serial || !prior->generation ||
        !p->pbuf || p->bss_index!=(returning ? 0 : 1) || p->buf_type || p->pparent || p->flags || p->status_code ||
        p->orchard_rx_seen || p->orchard_rx_revision || p->data_offset<PCIE_INTF_HEADER_LEN ||
        p->total_pcie_buf_len!=capacity || p->data_offset>capacity || p->data_len>capacity-p->data_offset ||
        a->rx_buf_size<PCIE_INTF_HEADER_LEN || p->data_len>a->rx_buf_size-PCIE_INTF_HEADER_LEN) return 0;
    const orchard_visit_wire *w=&a->orchard_policy.visit;
    const orchard_peer_binding *link=&prior->binding;
    return orchard_visit_listening(a,link,w->token,returning) && p->orchard_association==link->association &&
        orchard_current(a,a->priv[1],p->orchard_rx) && prior->before_ns>w->dispatched[returning] &&
        prior->after_ns>prior->before_ns;
}

/* The REMOVE needs a different, adapter-addressed ordinary station
 * receipt. Reuse Clock's descriptor checks. No payload is retained. */
static inline int orchard_visit_home(orchard_visit_evidence *s,mlan_adapter *a,
        const mlan_buffer *p,t_u32 capacity,const orchard_cross_event *prior)
{
    if (!orchard_visit_frame(s,a,p,capacity,prior,1)) return 0;
    const orchard_visit_wire *w=&a->orchard_policy.visit;
    const unsigned base=Rx_PD_SIZEOF(a);
    const t_u8 *raw=p->pbuf+p->data_offset;
    const unsigned kind=orchard_map_kind(raw,p->data_len,base,w->home);
    if (kind!=ORCHARD_MAP_NARROW && kind!=ORCHARD_MAP_WIDE) return 0;
    orchard_rx_stamp stamp={0};
    t_u64 at=0;
    if (!(((const RxPD *)raw)->flags&RXPD_FLAG_UCAST_PKT) ||
        __builtin_memcmp(raw+base+sizeof(rxpd_extra_info),a->orchard_policy.ports[0],6) ||
        !orchard_rx_timestamp(raw+base+__builtin_offsetof(rxpd_extra_info,timestamp),
                              sizeof(radiotap_timestamp),&stamp) ||
        !orchard_clock_now(a,&at) || at<=prior->after_ns) return 0;
    *s=(orchard_visit_evidence){.owner=a,.token=w->token,.first=*prior,.received=stamp,
                               .copied_ns=at,.returning=1};
    __builtin_memcpy(s->country,a->country_code,sizeof(s->country));
    return 1;
}

/* Take only the timestamp and a reduced channel mask before buffer
 * release. The worker may get the second clock latch after recycling. */
static inline int orchard_visit_capture(orchard_visit_evidence *s,mlan_adapter *a,
        const mlan_buffer *p,t_u32 capacity,const orchard_cross_event *prior)
{
    if (!orchard_visit_frame(s,a,p,capacity,prior,0)) return 0;
    const orchard_visit_wire *w=&a->orchard_policy.visit;
    const orchard_peer_binding *link=&prior->binding;
    const unsigned base=Rx_PD_SIZEOF(a),offset=base+sizeof(rxpd_extra_info);
    if ((base!=40 && base!=48) || p->data_len<=offset+sizeof(wlan_mgmt_pkt)) return 0;
    const t_u8 *raw=p->pbuf+p->data_offset,*extra=raw+base;
    const RxPD *r=(const RxPD *)raw;
    const unsigned len=wlan_le16_to_cpu(r->rx_pkt_length);
    const t_u32 info=wlan_le32_to_cpu(r->rx_info);
    if (r->bss_type!=MLAN_BSS_TYPE_WIFIDIRECT || r->bss_num ||
        r->flags!=(RXPD_FLAG_EXTRA_HEADER|RXPD_FLAG_RADIOTAP_HEADER_EXTRA) ||
        wlan_le16_to_cpu(r->rx_pkt_type)!=PKT_TYPE_MGMT_FRAME ||
        wlan_le16_to_cpu(r->rx_pkt_offset)!=offset || offset+len!=p->data_len ||
        ((info&RXPD_CHAN_MASK)>>5)!=w->channel ||
        (info&15)!=(w->channel==6 ? BAND_2GHZ : BAND_5GHZ) ||
        extra[__builtin_offsetof(rxpd_extra_info,plcp_crc_failed)]) return 0;
    const unsigned bytes=orchard_aw_action((const wlan_mgmt_pkt *)(raw+offset),len,
        link,extra[__builtin_offsetof(rxpd_extra_info,flags)]);
    const unsigned fields=offset+sizeof(wlan_mgmt_pkt)+OrchardMgmtAction;
    orchard_rx_stamp stamp={0};
    orchard_aw_timing t={0};
    t_u64 at=0;
    if (bytes<=OrchardMgmtAction || !orchard_aw_stamp(r,extra,w->channel,bytes,&stamp) ||
        !orchard_aw_decode_rate(raw+fields,bytes-OrchardMgmtAction,link->channel,
                                r->rate_info ? 0 : r->rx_rate,
#ifdef ORCHARD_PEER_EMBEDDED
                                MNULL, // Off-channel visits cannot use the same-channel exception.
#endif
                                &t) ||
        !orchard_aw_direct_source(&t,link) || !orchard_aw_interior(&t) ||
        !orchard_clock_now(a,&at) || at<=prior->after_ns) return 0;
    *s=(orchard_visit_evidence){.owner=a,.token=w->token,.first=*prior,.received=stamp,.copied_ns=at,
        .announced=orchard_visit_home_mask(t.sequence,w->home)};
    __builtin_memcpy(s->country,a->country_code,sizeof(s->country));
    return 1;
}
