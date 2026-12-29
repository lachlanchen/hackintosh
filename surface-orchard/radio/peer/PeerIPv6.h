// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerLifetime.h"
#include "PeerPacket.h"
#include "PeerHome.h"
#include "PeerSizes.h"

/* Experimental PCIe data path. The owner binds one synchronized
 * neighbor and its epochs; receiving a data packet cannot create a binding.
 * No scan, pairing, timing or authorization decisions belong in this parser. */
static inline int orchard_neighbor(const mlan_adapter *a, const orchard_peer_binding *link)
{
    static const t_u8 zero[6] = {0};
    return a && link && orchard_port(a, a->priv[1], 1) &&
           orchard_same_association(a, link->association) &&
           orchard_data_current(a, a->priv[1], link->epoch) &&
           orchard_home_primary(link->channel) &&
#ifdef ORCHARD_HOME_36
           (link->channel!=36 || (a->priv[0] &&
            a->priv[0]->curr_bss_params.bss_descriptor.channel==36)) &&
#endif
           !__builtin_memcmp(link->local, a->priv[1]->curr_addr, 6) &&
           __builtin_memcmp(link->remote, zero, 6) && !(link->remote[0] & 1) &&
           __builtin_memcmp(link->remote, link->local, 6) &&
           __builtin_memcmp(link->remote, a->priv[0]->curr_addr, 6);
}

typedef struct {
    t_u8 ethernet[14];
    const t_u8 *ipv6; /* borrowed until MLAN receive completion */
    t_u16 bytes;
    t_u16 sequence;
} orchard_peer_ipv6;

/* Before and after MLAN resolves bss_index. PCIe buffers arrive
 * zero-initialized; MLAN_BUF_TYPE_DATA is a TX tag. */
static inline const RxPD *orchard_ring_descriptor(const mlan_adapter *a,const mlan_buffer *p)
{
    if (!a || !p || !p->pbuf || p->buf_type || a->enable_net_mon || p->pparent || p->flags ||
        p->data_len < Rx_PD_SIZEOF(a) || a->rx_buf_size < PCIE_INTF_HEADER_LEN ||
        p->data_len > a->rx_buf_size - PCIE_INTF_HEADER_LEN)
        return 0;
    /* The PCIe ring uses MOAL_ALLOC_MLAN_BUFFER with a fixed headroom
     * followed by at most DMA_ALIGNMENT-1 bytes of padding. */
    const unsigned start = MLAN_RX_HEADER_LEN + PCIE_INTF_HEADER_LEN;
    if (p->data_offset < start || p->data_offset - start >= DMA_ALIGNMENT ||
        ((t_ptr)p->pbuf + p->data_offset - PCIE_INTF_HEADER_LEN) % DMA_ALIGNMENT)
        return 0;
    return (const RxPD *)(p->pbuf + p->data_offset);
}

static const t_u8 orchard_peer_snap[10] = {0xaa, 0xaa, 3, 0, 0x17, 0xf2, 8, 0, 3, 4};

#ifdef ORCHARD_PEER_RFC1042
/* The Marvell STA path removes one RFC1042 header and relocates the
 * addresses in place. Check both lengths before it destroys the outer
 * one. Only the normal Apple payload may use the extra eight bytes. */
static __attribute__((noinline)) int orchard_peer_envelope(const RxPD *rx)
{
    const t_u8 *mac=(const t_u8 *)rx+rx->rx_pkt_offset;
    const unsigned len=rx->rx_pkt_length;
    if (len<70 || len>OrchardInWireMax+8 || ((mac[12]<<8)|mac[13])!=(int)len-14) return 0;
    const t_u8 *snap=mac+14;
    if (!__builtin_memcmp(snap,orchard_peer_snap,sizeof(orchard_peer_snap)))
        return len<=OrchardInWireMax;
    static const t_u8 rfc[6]={0xaa,0xaa,3,0,0,0};
    return len>=78 && !__builtin_memcmp(snap,rfc,sizeof(rfc)) &&
           ((snap[6]<<8)|snap[7])==(int)len-22 &&
           !__builtin_memcmp(snap+8,orchard_peer_snap,sizeof(orchard_peer_snap));
}
#endif

#ifdef ORCHARD_PEER_RX_INFO
#if !defined(ORCHARD_RX_QUALITY) || !defined(ORCHARD_PEER_RFC1042)
#error "Only the isolated peer build understands the radio header and both envelopes"
#endif
// Both MLAN entry points run this check after validating the complete
// PCIe span. No timestamp from a data packet may set the peer clock.
static __attribute__((noinline)) int orchard_peer_radio_info(const mlan_adapter *a,const RxPD *rx)
{
    const unsigned base=Rx_PD_SIZEOF(a),offset=rx->rx_pkt_offset;
    const unsigned flags=rx->flags&~RXPD_FLAG_UCAST_PKT;
    if (!flags) return offset==base || offset==sizeof(RxPD);
    if (a->card_type!=CARD_TYPE_PCIE8897 ||
        flags!=(RXPD_FLAG_EXTRA_HEADER|RXPD_FLAG_RADIOTAP_HEADER_EXTRA) ||
        offset!=base+sizeof(rxpd_extra_info)) return 0;
    const t_u8 *info=(const t_u8 *)rx+base;
    // NXP bit 6 means FCS passed. Never trim a supposed MPDU trailer
    // from an already translated 802.3 frame or accept a PLCP error.
    if (info[__builtin_offsetof(rxpd_extra_info,flags)]!=0x40 ||
        info[__builtin_offsetof(rxpd_extra_info,plcp_crc_failed)]) return 0;
    const t_u8 *mac=(const t_u8 *)rx+offset;
    if (rx->flags&RXPD_FLAG_UCAST_PKT)
        return !(mac[0]&1) && !__builtin_memcmp(mac,a->priv[1]->curr_addr,6);
    return mac[0]==0x33 && mac[1]==0x33;
}
#endif

/* The RxPD has a 9-bit channel, pkt_rxinfo only 8. Check it before
 * conversion, without accepting another band, monitor traffic or A-MSDUs. */
static inline int orchard_peer_descriptor(const mlan_adapter *a, const mlan_buffer *p)
{
#ifdef ORCHARD_PEER_RFC1042
    if (!a || !p || p->total_pcie_buf_len!=(t_u64)a->rx_buf_size+DMA_ALIGNMENT+MLAN_RX_HEADER_LEN ||
        p->data_offset>p->total_pcie_buf_len || p->data_len>p->total_pcie_buf_len-p->data_offset)
        return 0;
#endif
    const RxPD *rx=orchard_ring_descriptor(a,p);
    if (!rx || p->bss_index != 1 || !orchard_data_current(a, a->priv[1], p->orchard_rx) ||
        !orchard_same_association(a, p->orchard_association) ||
        a->priv[1]->bss_index != 1 || !a->priv[1]->rx_pkt_info) return 0;
    const unsigned channel = (rx->rx_info & RXPD_CHAN_MASK) >> 5;
    return rx->bss_type == MLAN_BSS_TYPE_WIFIDIRECT && !rx->bss_num &&
           !rx->rx_pkt_type &&
#ifndef ORCHARD_PEER_RX_INFO
           !(rx->flags & ~RXPD_FLAG_UCAST_PKT) &&
#endif
           rx->rx_pkt_offset >= Rx_PD_SIZEOF(a) && rx->rx_pkt_length >= 70 &&
#ifdef ORCHARD_PEER_RFC1042
           (t_u32)rx->rx_pkt_offset+rx->rx_pkt_length==p->data_len &&
#ifdef ORCHARD_PEER_RX_INFO
           orchard_peer_radio_info(a,rx) &&
#endif
           orchard_peer_envelope(rx) &&
#else
           rx->rx_pkt_length <= OrchardInWireMax && rx->rx_pkt_offset + rx->rx_pkt_length == (int)p->data_len &&
#endif
#ifdef ORCHARD_HOME_36
           orchard_home_primary(channel) &&
           (channel!=36 || (a->priv[0] && a->priv[0]->curr_bss_params.bss_descriptor.channel==36)) &&
#else
           // Keep the original expression for the pinned Clock kext.
           (channel == 6 || channel == 44 || channel == 149) &&
#endif
           (rx->rx_info & 0xf) == (channel == 6 ? BAND_2GHZ : BAND_5GHZ);
}

static inline int orchard_link_local(const t_u8 *ip)
{
    static const t_u8 prefix[8] = {0xfe, 0x80};
    static const t_u8 zero[8] = {0};
    return !__builtin_memcmp(ip, prefix, 8) && __builtin_memcmp(ip + 8, zero, 8);
}

static inline int orchard_peer_datagram(const t_u8 *mac, const t_u8 *ip, unsigned bytes,
                                         const t_u8 *src, const t_u8 *dst)
{
    if (bytes < 40 || bytes > OrchardInMax-14 || __builtin_memcmp(mac + 6, src, 6) ||
        ip[0] >> 4 != 6 || ((ip[4] << 8) | ip[5]) != (int)bytes - 40 ||
        !orchard_link_local(ip + 8))
        return 0;
    if (ip[24] == 0xff)
        return ip[25] == 2 && mac[0] == 0x33 && mac[1] == 0x33 &&
               !__builtin_memcmp(mac + 2, ip + 36, 4);
    return orchard_link_local(ip + 24) && !__builtin_memcmp(mac, dst, 6);
}

static inline int orchard_peer_frame(const t_u8 *frame, unsigned len, const t_u8 *src, const t_u8 *dst)
{
    return len >= 70 && len <= OrchardInWireMax && ((frame[12] << 8) | frame[13]) == (int)len - 14 &&
           !__builtin_memcmp(frame + 14, orchard_peer_snap, sizeof(orchard_peer_snap)) &&
           !frame[26] && !frame[27] && frame[28] == 0x86 && frame[29] == 0xdd &&
           orchard_peer_datagram(frame, frame + 30, len - 30, src, dst);
}

/* MLAN leaves Apple's 802.3/SNAP OUI in place. Capacity is the actual
 * host allocation, not the length reported by RX. */
static inline int orchard_peer_receive(const mlan_adapter *a, const mlan_buffer *p,
                                        t_u32 capacity, const orchard_peer_binding *link,
                                        orchard_peer_ipv6 *out)
{
    if (!p || !out || p->bss_index != 1 || !p->pbuf || p->buf_type || p->pparent ||
        p->flags || p->data_offset > capacity || p->data_len > capacity - p->data_offset ||
        !orchard_neighbor(a, link) || !orchard_current(a, a->priv[1], p->orchard_rx) ||
        p->orchard_association != link->association ||
        !a->priv[1]->rx_pkt_info || p->u.rx_info.channel != link->channel)
        return 0;
    const t_u8 *frame = p->pbuf + p->data_offset;
    if (!orchard_peer_frame(frame, p->data_len, link->remote, link->local))
        return 0;

    __builtin_memcpy(out->ethernet, frame, 12);
    out->ethernet[12] = 0x86;
    out->ethernet[13] = 0xdd;
    out->sequence = (t_u16)(frame[24] | (frame[25] << 8));
    out->ipv6 = frame + 30;
    out->bytes = (t_u16)(p->data_len - 30);
    return 1;
}

/* Only the no-retune path is eligible. Recheck the association, current
 * channel and remaining budget at every ownership boundary. The clock is
 * continuous across sleep; a waking machine cannot reuse yesterday's slot. */
static inline int orchard_home_usable(const mlan_adapter *a, const orchard_peer_binding *link,
                                      const orchard_home_slot *slot)
{
    static const t_u8 zero[6] = {0};
    if (!slot || !orchard_neighbor(a, link) || slot->channel != link->channel ||
        slot->association != link->association ||
        slot->end_ns <= slot->start_ns || slot->end_ns - slot->start_ns > 16384000 ||
        !slot->worst_ns || (slot->bssid[0] & 1) || !__builtin_memcmp(slot->bssid, zero, 6) ||
        !__builtin_memcmp(slot->bssid, link->local, 6) || !__builtin_memcmp(slot->bssid, link->remote, 6) ||
        a->hw_status != WlanHardwareStatusReady || a->ps_state != PS_STATE_AWAKE ||
        a->radio_on != MTRUE || a->hs_activated || a->scan_processing || a->remain_on_channel ||
        a->tx_lock_flag || a->priv[1]->tx_pause || a->priv[1]->media_connected ||
        a->priv[1]->port_open || !a->callbacks.moal_get_boot_ktime)
        return 0;
    const mlan_private *sta = a->priv[0];
    if (sta->media_connected != MTRUE || sta->bss_mode != MLAN_BSS_MODE_INFRA ||
        sta->port_open != MTRUE || sta->tx_pause || !__builtin_memcmp(slot->bssid, sta->curr_addr, 6) ||
        sta->curr_bss_params.bss_descriptor.channel != slot->channel ||
        __builtin_memcmp(sta->curr_bss_params.bss_descriptor.mac_address, slot->bssid, 6))
        return 0;
    return 1;
}

static inline int orchard_home_current(const mlan_adapter *a, const orchard_peer_binding *link,
                                       const orchard_home_slot *slot, t_u64 previous, t_u64 *observed)
{
    if (!orchard_home_usable(a,link,slot)) return 0;
    t_u64 now = 0;
    if (a->callbacks.moal_get_boot_ktime(a->pmoal_handle, &now) != MLAN_STATUS_SUCCESS ||
        !orchard_home_usable(a,link,slot) || !now || now < previous ||
        now < slot->start_ns || now >= slot->end_ns ||
        slot->worst_ns > slot->end_ns - now)
        return 0;
    if (observed) *observed = now;
    return 1;
}
