// SPDX-License-Identifier: GPL-2.0-only
// In-memory extra header, already bound peer and test TLVs. Not a radio
// capture or a sender. The two synthetic clocks have a deliberate offset.
static void arrived(orchard_aw_observation *out, const orchard_peer_binding *link,
                    const t_u8 fields[77], t_u64 tsf, int nanos)
{
    t_u8 bytes[280]={0};
    mlan_buffer p={.pbuf=bytes,.data_offset=3,.bss_index=1,.orchard_association=link->association};
    orchard_stamp(&adapter,p.orchard_rx);
    const t_u32 saved=adapter.rx_buf_size;
    adapter.rx_buf_size=sizeof(bytes);
    t_u8 *raw=bytes+p.data_offset;
    RxPD *r=(RxPD *)raw;
    const unsigned base=Rx_PD_SIZEOF((&adapter)), offset=base+sizeof(rxpd_extra_info);
    const unsigned ies=offset+sizeof(wlan_mgmt_pkt);
    p.data_len=ies+77;
    r->bss_type=MLAN_BSS_TYPE_WIFIDIRECT;
    r->rx_pkt_type=PKT_TYPE_MGMT_FRAME;
    r->flags=RXPD_FLAG_EXTRA_HEADER|RXPD_FLAG_RADIOTAP_HEADER_EXTRA;
    r->rx_info=(44<<5)|BAND_5GHZ;
    r->rx_pkt_offset=offset;
    r->rx_pkt_length=p.data_len-offset;
    wlan_mgmt_pkt *f=(wlan_mgmt_pkt *)(raw+offset);
    f->frm_len=77;
    f->wlan_header.frm_ctl=0xd0;
    __builtin_memcpy(f->wlan_header.addr2,link->remote,6);
    __builtin_memcpy(raw+ies,fields,77);
    t_u8 *t=raw+base+__builtin_offsetof(rxpd_extra_info,timestamp);
    const t_u64 device=(tsf+7654321)*1000;
    const t_u64 tick=nanos ? device : device/1000;
    __builtin_memcpy(t,&tick,8);
    store16(t+8,nanos ? 2000 : 2);
    t[10]=nanos ? 2 : 1;
    t[11]=2;
    orchard_rx_latch l={*link,device-10000000,tsf-10001,tsf-9999};
    orchard_rx_latch h={*link,device+100000,tsf+99,tsf+101};
    orchard_rx_stamp stamp={0};
    const t_u32 card=adapter.card_type;
    adapter.card_type=0;
    assert(!orchard_rx_evidence(&adapter,&p,sizeof(bytes),link,&stamp));
    adapter.card_type=card;
    assert(orchard_rx_evidence(&adapter,&p,sizeof(bytes),link,&stamp));
    assert(stamp.early_ns==device-2000 && stamp.late_ns==device+(nanos ? 2001 : 3000));
    for (unsigned i=0;i<12;++i) assert(!orchard_rx_timestamp(t,i,&stamp));
    const t_u8 units=t[10];
    for (unsigned i=0;i<65536;++i) {
        store16(t+10,i);
        assert(orchard_rx_timestamp(t,12,&stamp)==(i==0x202u || (!nanos && i==0x201u)));
    }
    t[10]=units;
    t[11]=2;
    for (unsigned i=0;i<p.data_len+p.data_offset;++i)
        assert(!orchard_rx_evidence(&adapter,&p,i,link,&stamp));
    const unsigned errors=24;
    for (unsigned fault=0;fault<errors;++fault) {
        t_u8 copy[sizeof(bytes)];
        __builtin_memcpy(copy,bytes,sizeof(copy));
        orchard_rx_latch x=l,y=h;
        mlan_buffer trial=p;
        unsigned start=ies;
        switch (fault) {
        case 0: ++x.binding.association; break;
        case 1: ++y.binding.epoch[0]; break;
        case 2: ++x.binding.remote[3]; break;
        case 3: y.device_ns=x.device_ns; break;
        case 4: x.device_ns=device-1999; break;
        case 5: y.first_us+=5000; y.last_us+=5000; break;
        case 6: x.first_us-=1200; break;
        case 7: y.last_us=~(t_u64)0; break;
        case 8: t[11]|=1; break;
        case 9: __builtin_memset(t,255,8); break;
        case 10: __builtin_memset(t+8,0,2); break;
        case 11: r->flags^=RXPD_FLAG_EXTRA_HEADER; break;
        case 12: r->flags^=RXPD_FLAG_RADIOTAP_HEADER_EXTRA; break;
        case 13: r->rx_info^=256<<5; break;
        case 14: --r->rx_pkt_offset; break;
        case 15: r->rx_pkt_type=0; break;
        case 16: f->frm_len=0; break;
        case 17: ++f->wlan_header.addr2[4]; break;
        case 18: raw[base+__builtin_offsetof(rxpd_extra_info,plcp_crc_failed)]=1; break;
        case 19: ++trial.orchard_rx[1]; break;
        case 20: ++trial.orchard_association; break;
        case 21: --start; break;
        case 22: trial.bss_index=0; break;
        case 23: trial.data_offset=~(t_u32)0; break;
        }
        orchard_aw_observation unused={.late=17};
        assert(!orchard_aw_receive_time(&unused,&adapter,&trial,sizeof(bytes),link,start,77,&x,&y,100));
        assert(unused.late==17 && !unused.early);
        __builtin_memcpy(bytes,copy,sizeof(bytes));
    }
    assert(orchard_aw_receive_time(out,&adapter,&p,sizeof(bytes),link,ies,77,&l,&h,100));
    assert(out->early<=tsf-3 && out->late>=tsf+3 && out->late-out->early<20);
    adapter.rx_buf_size=saved;
}
