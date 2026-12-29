// SPDX-License-Identifier: GPL-2.0-only
// The optional radio header precedes the entire 802.3 frame. Do not
// confuse this offset with MLAN's later RFC1042 address relocation.
static RxPD *tagged(unsigned ip,int outer,int group)
{
    RxPD *d=outer ? wrapped(ip) : prepare(link.channel,ip-40);
    const unsigned base=Rx_PD_SIZEOF((&adapter));
    const unsigned offset=base+sizeof(rxpd_extra_info);
    assert(offset>d->rx_pkt_offset && packet.data_offset+offset+d->rx_pkt_length<=sizeof(storage));
    t_u8 *body=(t_u8 *)d+offset;
    __builtin_memmove(body,(t_u8 *)d+d->rx_pkt_offset,d->rx_pkt_length);
    __builtin_memset((t_u8 *)d+base,0,sizeof(rxpd_extra_info));
    ((t_u8 *)d)[base+__builtin_offsetof(rxpd_extra_info,flags)]=0x40;
    d->flags=RXPD_FLAG_EXTRA_HEADER|RXPD_FLAG_RADIOTAP_HEADER_EXTRA;
    if (!group) d->flags|=RXPD_FLAG_UCAST_PKT;
    packet.data_len+=offset-d->rx_pkt_offset;
    start+=offset-d->rx_pkt_offset;
    d->rx_pkt_offset=offset;
    if (group) {
        const t_u8 dst[6]={0x33,0x33,0,0,0,0xfb};
        __builtin_memcpy(body,dst,6);
        storage[start+54]=0xff;
        storage[start+55]=2;
        storage[start+69]=0xfb;
    }
    return d;
}

static void radio_info(void)
{
    const t_u8 channels[]={6,36,44,149};
    const t_u32 cap=adapter.fw_cap_ext;
    const unsigned first=passed,initial=released;
    adapter.card_type=CARD_TYPE_PCIE8897;
    adapter.callbacks.moal_memcpy_ext=copy_header;
    for (unsigned mode=0;mode<2;++mode) {
        adapter.fw_cap_ext=mode ? FW_CAPINFO_EASY_MESH : 0;
        assert(Rx_PD_SIZEOF((&adapter))==(mode ? 48 : 40));
        for (unsigned c=0;c<sizeof(channels);++c) {
            link.channel=channels[c];
            station.curr_bss_params.bss_descriptor.channel=link.channel;
            for (unsigned kind=0;kind<4;++kind) {
                for (unsigned ip=40;ip<=1500;++ip) {
                    tagged(ip,kind&1,kind&2);
#ifdef ORCHARD_PEER_RX_INFO
                    deliver(1);
#else
                    deliver(0);
#endif
                }
            }
        }
    }
    printf("Radio metadata: %u/%u IPv6 packets through MLAN.\n",passed-first,released-initial);
#ifdef ORCHARD_PEER_RX_INFO
    assert(passed-first==46752 && released-initial==46752);
    const unsigned before=header_regions,bad=rejected;
    for (unsigned mode=0;mode<2;++mode) {
        adapter.fw_cap_ext=mode ? FW_CAPINFO_EASY_MESH : 0;
        const unsigned base=Rx_PD_SIZEOF((&adapter));
        for (unsigned flags=0;flags<256;++flags) for (unsigned crc=0;crc<256;++crc) {
            if (flags==0x40 && !crc) continue;
            RxPD *d=tagged(1500,1,0);
            t_u8 *info=(t_u8 *)d+base;
            info[__builtin_offsetof(rxpd_extra_info,flags)]=flags;
            info[__builtin_offsetof(rxpd_extra_info,plcp_crc_failed)]=crc;
            deliver(0);
        }
        for (unsigned group=0;group<2;++group) {
            for (unsigned flags=0;flags<256;++flags) {
                RxPD *d=tagged(40,1,group);
                if (flags==d->flags) continue;
                d->flags=flags;
                deliver(0);
            }
            for (unsigned n=0;n<14;++n) {
                RxPD *d=tagged(n&1 ? 1500 : 40,1,group);
                switch(n) {
                case 0: --d->rx_pkt_offset; ++d->rx_pkt_length; break;
                case 1: ++d->rx_pkt_offset; --d->rx_pkt_length; break;
                case 2: --packet.data_len; break;
                case 3: d->rx_pkt_offset=65535; break;
                case 4: --packet.total_pcie_buf_len; break;
                case 5: d->rx_info^=1; break;
                case 6: d->rx_info^=256<<5; break;
                case 7: d->rx_pkt_type=PKT_TYPE_AMSDU; break;
                case 8: d->rx_pkt_type=PKT_TYPE_MGMT_FRAME; break;
                case 9: ++d->bss_num; break;
                case 10: ++packet.orchard_association; break;
                case 11: ++packet.orchard_rx[1]; break;
                case 12: storage[start-8]^=1; break;
                case 13: adapter.card_type=0; break;
                }
                deliver(0);
                adapter.card_type=CARD_TYPE_PCIE8897;
            }
        }
    }
    assert(header_regions==before);
    printf("Radio metadata: %u invalid combinations refused before conversion.\n",rejected-bad);
#else
    assert(passed==first && released-initial==46752);
#endif
    adapter.fw_cap_ext=cap;
    adapter.card_type=0;
    link.channel=6;
    station.curr_bss_params.bss_descriptor.channel=0;
}
