// SPDX-License-Identifier: GPL-2.0-only
// Link MLAN's 802.3 receive routine to a synthetic host. No radio or sockets.
#include <assert.h>
#include <stdio.h>
#include "mlan.h"
#include "mlan_join.h"
#include "mlan_util.h"
#include "mlan_fw.h"
#include "mlan_main.h"
#include "PeerIPv6.h"

static mlan_adapter adapter;
static mlan_private station, peer;
static mlan_buffer packet;
static orchard_peer_binding link = {
    .local = {2, 1, 2, 3, 4, 5}, .remote = {2, 6, 7, 8, 9, 10}, .channel = 6
};
static t_u8 storage[2048];
static unsigned passed, released, rejected;
static t_u32 start;
static t_u16 sequence;
static int expect_station;

static t_s32 compare(t_void *ctx, const t_void *a, const t_void *b, t_u32 len)
{
    (void)ctx;
    return __builtin_memcmp(a, b, len);
}
static mlan_status now(t_void *ctx, t_u32 *sec, t_u32 *usec)
{
    (void)ctx;
    *sec = 1;
    *usec = 0;
    return MLAN_STATUS_SUCCESS;
}
t_u32 wlan_index_to_data_rate(pmlan_adapter a, t_u8 rate, t_u8 info, t_u8 ext)
{
    assert(a == &adapter && !rate && !info && !ext);
    return 1;
}
sta_node *wlan_add_station_entry(mlan_private *p, t_u8 *mac)
{
    (void)p; (void)mac;
    assert(0);
    return NULL;
}
t_void wlan_hold_tdls_packets(pmlan_private p, t_u8 *mac)
{
    (void)p; (void)mac;
    assert(0);
}

static mlan_status receive(t_void *ctx, pmlan_buffer p)
{
    assert(!ctx && p == &packet);
    orchard_peer_ipv6 view = {0};
    const int decoded = orchard_peer_receive(&adapter, p, sizeof(storage), &link, &view);
    if (expect_station) {
        assert(!decoded && !p->bss_index && p->data_offset == start);
    } else if (!decoded) {
        assert(!view.ipv6 && !view.bytes);
        return MLAN_STATUS_FAILURE;
    } else {
        assert(view.ipv6 == storage + start + 30 && view.bytes == p->data_len - 30);
        assert(view.sequence == sequence && p->data_offset == start);
        assert(!__builtin_memcmp(view.ethernet, storage + start, 12));
        assert(view.ethernet[12] == 0x86 && view.ethernet[13] == 0xdd);
    }
    ++passed;
    return MLAN_STATUS_SUCCESS;
}

static mlan_status complete(pmlan_adapter a, pmlan_buffer p, mlan_status status)
{
    assert(a == &adapter && p == &packet);
    if (status != MLAN_STATUS_SUCCESS) ++rejected;
    ++released;
    return status;
}

static RxPD *prepare(unsigned channel, unsigned bytes)
{
    static const t_u8 apple[16] = {0xaa, 0xaa, 3, 0, 0x17, 0xf2, 8, 0,
                                   3, 4, 0, 0, 0, 0, 0x86, 0xdd};
    assert(bytes <= OrchardInPayloadMax+1);
    const t_u32 pad = (-(t_ptr)(storage + MLAN_RX_HEADER_LEN)) % DMA_ALIGNMENT;
    packet = (mlan_buffer){.pbuf = storage, .data_offset = MLAN_RX_HEADER_LEN + pad + PCIE_INTF_HEADER_LEN,
                           .data_len = sizeof(RxPD) + 70 + bytes, .bss_index = 1};
    packet.total_pcie_buf_len=sizeof(storage);
    orchard_stamp(&adapter, packet.orchard_rx);
    packet.orchard_association=orchard_association(&adapter);
    __builtin_memset(storage, 0, sizeof(storage));
    RxPD *pd = (RxPD *)(storage + packet.data_offset);
    pd->bss_type = MLAN_BSS_TYPE_WIFIDIRECT;
    pd->rx_pkt_length = 70 + bytes;
    pd->rx_pkt_offset = sizeof(RxPD);
    pd->rx_info = (channel << 5) | (link.channel == 6 ? BAND_2GHZ : BAND_5GHZ);
    start = packet.data_offset + pd->rx_pkt_offset;
    t_u8 *frame = storage + start;
    __builtin_memcpy(frame, link.local, 6);
    __builtin_memcpy(frame + 6, link.remote, 6);
    frame[12] = (56 + bytes) >> 8;
    frame[13] = (t_u8)(56 + bytes);
    __builtin_memcpy(frame + 14, apple, sizeof(apple));
    frame[24] = (t_u8)sequence;
    frame[25] = sequence >> 8;
    t_u8 *ip = frame + 30;
    ip[0] = 0x60;
    ip[4] = bytes >> 8;
    ip[5] = (t_u8)bytes;
    ip[6] = 59; /* No next header */
    ip[7] = 255;
    ip[8] = ip[24] = 0xfe;
    ip[9] = ip[25] = 0x80;
    ip[23] = 2;
    ip[39] = 3;
    return pd;
}

static void deliver(int expected)
{
    const unsigned count = released, successes = passed;
    assert(wlan_process_rx_packet(&adapter, &packet) ==
           (expected ? MLAN_STATUS_SUCCESS : MLAN_STATUS_FAILURE));
    assert(released == count + 1 && passed == successes + expected);
}

#if defined(ORCHARD_TX_RECEIPT) && !defined(ORCHARD_LEGACY_RX)
static unsigned header_regions;
static void *copy_header(void *ctx,void *dst,const void *src,t_u32 length,t_u32 capacity)
{
    assert(!ctx && length==6 && capacity==6);
    ++header_regions;
    return __builtin_memcpy(dst,src,length);
}

// An outer RFC1042 header adds eight bytes that MLAN strips before
// handing the resulting Apple frame to the peer decoder.
static RxPD *wrapped(unsigned ip)
{
    RxPD *desc=prepare(link.channel,ip-40);
    const unsigned old=desc->rx_pkt_length;
    t_u8 *mac=storage+start;
    const t_u8 llc[]={0xaa,0xaa,3,0,0,0};
    assert(start+old+8<=sizeof(storage));
    __builtin_memmove(mac+20,mac+12,old-12);
    __builtin_memcpy(mac+14,llc,6);
    desc->rx_pkt_length+=8;
    mac[12]=(old-6)>>8;
    mac[13]=(t_u8)(old-6);
    packet.data_len+=8;
    start+=8;
    return desc;
}

static void wrapped_lengths(void)
{
    adapter.callbacks.moal_memcpy_ext=copy_header;
    unsigned accepted=0;
    for (unsigned ip=40;ip<=1501;++ip) {
        sequence=(t_u16)(ip*719);
        wrapped(ip);
#ifdef ORCHARD_PEER_RFC1042
        const int expected=ip<=1500;
#else
        const int expected=ip<=1492;
#endif
        const unsigned previous=header_regions;
        deliver(expected);
        assert(header_regions==previous+2*expected);
        accepted+=expected;
    }
    printf("RFC1042 RX: %u/1461 valid lengths through MLAN; 1501 rejected.\n",accepted);
#ifdef ORCHARD_PEER_RFC1042
    unsigned invalid=0;
    const unsigned clean=header_regions;
    for (unsigned ip=40;ip<=1500;ip+=1460) {
        // Ethernet length, outer SNAP/length and inner Apple prefix.
        for (unsigned pos=12;pos<32;++pos) {
            for (unsigned bit=0;bit<8;++bit) {
                wrapped(ip);
                storage[start-8+pos]^=1u<<bit;
                deliver(0);
                ++invalid;
            }
        }
        for (unsigned fault=0;fault<6;++fault) {
            RxPD *d=wrapped(ip);
            switch (fault) {
            case 0: --packet.total_pcie_buf_len; break;
            case 1: ++packet.total_pcie_buf_len; break;
            case 2: packet.total_pcie_buf_len=packet.data_offset+packet.data_len-1; break;
            case 3: ++d->rx_pkt_offset; break;
            case 4: --d->rx_pkt_length; break;
            case 5: d->rx_pkt_type=PKT_TYPE_AMSDU; break;
            }
            deliver(0);
            ++invalid;
        }
    }
    assert(header_regions==clean);
    wrapped(1500);
    storage[start+35]^=1;
    deliver(0);
    assert(header_regions==clean+2);
    wrapped(1500);
    const t_u8 group[6]={0x33,0x33,0,0,0,0xfb};
    __builtin_memcpy(storage+start-8,group,6);
    storage[start+54]=0xff;
    storage[start+55]=2;
    storage[start+69]=0xfb;
    deliver(1);
    assert(header_regions==clean+4);
    printf("RFC1042 RX: %u rejected before conversion, bad IPv6 length rejected after, multicast passed.\n",
           invalid);
#endif
}
#endif

#ifndef ORCHARD_LEGACY_RX
#ifdef ORCHARD_PEER_RX_INFO
#include "peer_radio_info.inc"
#endif
static void exercise(void)
{
    const t_u8 radio[] = {6, 44, 149};
    for (unsigned i = 0; i < sizeof(radio); ++i) {
        link.channel = radio[i];
        for (unsigned ch = 0; ch < 512; ++ch) {
            prepare(ch, 8);
            deliver(ch == link.channel);
        }
        for (unsigned bytes = 0; bytes <= OrchardInPayloadMax; ++bytes) {
            sequence = (t_u16)(bytes * 113);
            prepare(link.channel, bytes);
            deliver(1);
            prepare(link.channel, bytes);
            t_u8 *frame = storage + start;
            const t_u8 group[6] = {0x33, 0x33, 0, 0, 0, 0xfb};
            __builtin_memcpy(frame, group, 6);
            frame[54] = 0xff;
            frame[55] = 2;
            frame[69] = 0xfb;
            deliver(1);
            orchard_peer_ipv6 view = {0};
            frame[5] ^= 1;
            assert(!orchard_peer_receive(&adapter, &packet, sizeof(storage), &link, &view));
            frame[5] ^= 1;
            frame[55] = 5;
            assert(!orchard_peer_receive(&adapter, &packet, sizeof(storage), &link, &view));
        }
        prepare(link.channel,OrchardInPayloadMax+1);
        deliver(0);
    }
    link.channel = 6;
#ifdef ORCHARD_TX_RECEIPT
    wrapped_lengths();
#ifdef ORCHARD_PEER_RX_INFO
    radio_info();
#endif
#endif
#ifdef ORCHARD_PEER_FULL_RX
    // The former cap lost long peer responses. Exercise exact IP sizes
    // independently of the loop's symbolic maximum and the TX budget.
    assert(OrchardInMax==1514 && OrchardOutMax==1498);
    for (unsigned n=1484; n<=1501; ++n) {
        prepare(6,n-40);
        deliver(n<=1500);
        if (n>1500) continue;
        prepare(6,n-40);
        storage[start+13]^=1;
        deliver(0);
        prepare(6,n-40);
        storage[start+35]^=1;
        deliver(0);
    }
    puts("Peer RX: accepted 1484..1500 IPv6, refused 1501 and mismatched inner or outer lengths.");
#endif
    for (unsigned n = 0; n <= 65535; ++n) {
        sequence = n;
        prepare(6, 32);
        deliver(1);
    }
    printf("Passed: %u peer lengths and destinations on 3 channels; 1,536 channel values and all 65,536 sequences.\n",
           3u * (OrchardInPayloadMax+1) * 2);
    for (unsigned i = 0; i < 30; ++i) {
        if (i == 24 || i == 25) continue;
        for (unsigned bit = 0; bit < 8; ++bit) {
            prepare(6, 4);
            storage[start + i] ^= 1 << bit;
            deliver(0);
        }
    }
    for (unsigned i = 0; i < 70; ++i) {
        RxPD *desc = prepare(6, 0);
        desc->rx_pkt_length = i;
        packet.data_len -= 70 - i;
        deliver(0);
    }

    for (unsigned i = 0; i < 20; ++i) {
        RxPD *desc = prepare(6, 0);
        switch (i) {
        case 0: desc->rx_info |= 1; break;
        case 1: desc->rx_pkt_type = PKT_TYPE_AMSDU; break;
        case 2: desc->bss_type = MLAN_BSS_TYPE_STA; break;
        case 3: desc->bss_num = 1; break;
        case 4: desc->flags = RXPD_FLAG_EXTRA_HEADER; break;
        case 5: desc->rx_pkt_offset -= 1; break;
        case 6: ++packet.data_len; break;
        case 7: packet.flags = MLAN_BUF_FLAG_NET_MONITOR; break;
        case 8: packet.buf_type = MLAN_BUF_TYPE_CMD; break;
        case 9: packet.orchard_rx[1] += 2; break;
        case 10: storage[start + 30] = 0x40; break;
        case 11: storage[start + 35] = 8; break;
        case 12: storage[start + 38] = 0xff; break;
        case 13: storage[start + 55] = 0; break;
        case 14: storage[start + 69] = 0; break;
        case 15: ++packet.data_offset; break;
        case 16: packet.data_offset -= DMA_ALIGNMENT; break;
        case 17: packet.data_offset += DMA_ALIGNMENT; break;
        case 18: packet.data_offset = (t_u32)-1; break;
        case 19: packet.data_len = adapter.rx_buf_size; break;
        }
        deliver(0);
    }

    prepare(6, OrchardInPayloadMax);
    deliver(1);
    orchard_peer_ipv6 out = {0};
    const t_u32 end = packet.data_offset + packet.data_len;
    for (unsigned i = 0; i < end; ++i)
        assert(!orchard_peer_receive(&adapter, &packet, i, &link, &out));
    assert(orchard_peer_receive(&adapter, &packet, end, &link, &out));
    packet.data_offset = (t_u32)-1;
    assert(!orchard_peer_receive(&adapter, &packet, (t_u32)-1, &link, &out));
    prepare(6, 0);
    orchard_retire(&peer);
    assert(orchard_publish(&peer));
    deliver(0); /* queued before reset */
    prepare(6, 0);
    deliver(0); /* current RX but stale neighbor */
    orchard_stamp(&adapter, link.epoch);
    prepare(6, 0);
    deliver(1);
    prepare(6, 0);
    orchard_association_changed(&station);
    deliver(0); /* packet completed on the old association */
    prepare(6, 0);
    deliver(0); /* current packet, old synchronized peer */
    link.association=orchard_association(&adapter);
    prepare(6, 0);
    orchard_association_changed(&peer); /* a peer event is not an AP change */
    deliver(1);
    adapter.orchard_association=~(t_u64)0-1;
    orchard_association_changed(&station);
    orchard_association_changed(&station);
    link.association=orchard_association(&adapter);
    assert(link.association==~(t_u64)0);
    prepare(6, 0);
    deliver(0); /* saturation disables peers, but not ordinary station RX */
    prepare(6, 0);
    packet.bss_index = 0;
    expect_station = 1;
    deliver(1); /* station callback, never a peer */
    assert(released == passed + rejected);
    printf("Passed: %u invalid packets rejected, station and peer isolated, %u single completions.\n",
           rejected, released);
}
#endif

int main(void)
{
    adapter.priv_num = 2;
    adapter.priv[0] = &station;
    adapter.priv[1] = &peer;
    adapter.rx_buf_size = sizeof(storage) - MLAN_RX_HEADER_LEN - DMA_ALIGNMENT;
    adapter.callbacks.moal_get_system_time = now;
    adapter.callbacks.moal_memcmp = compare;
    adapter.callbacks.moal_recv_packet = receive;
    adapter.ops.data_complete = complete;
    peer.adapter = station.adapter = &adapter;
    peer.bss_type = MLAN_BSS_TYPE_WIFIDIRECT;
    station.bss_type = MLAN_BSS_TYPE_STA;
    peer.frame_type = station.frame_type = MLAN_DATA_FRAME_TYPE_ETH_II;
    peer.bss_role = station.bss_role = MLAN_BSS_ROLE_STA;
    peer.bss_index = 1;
    peer.rx_pkt_info = 1;
    station.curr_addr[0] = 2;
    __builtin_memcpy(peer.curr_addr, link.local, 6);
    assert(orchard_publish(&station) && orchard_publish(&peer));
    orchard_association_changed(&station);
    link.association=orchard_association(&adapter);
    orchard_stamp(&adapter, link.epoch);
    prepare(6, 1);
    deliver(1);
    prepare(262, 1);
#ifdef ORCHARD_LEGACY_RX
    deliver(1);
    puts("Reproduced: stock MLAN reports channel 262 as 6 before the receive callback.");
#else
    deliver(0);
    puts("PASS: full RX channel checked before conversion.");
    exercise();
#endif
    return 0;
}
