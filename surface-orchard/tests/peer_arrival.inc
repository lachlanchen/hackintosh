// SPDX-License-Identifier: GPL-2.0-only
// In-memory descriptor, action envelope and test TLVs. Not a radio
// capture or a sender. The two synthetic clocks have a deliberate offset.
#include <zlib.h>

static int orchard_aw_receive_time(orchard_aw_observation *out,const mlan_adapter *a,
        const mlan_buffer *p,t_u32 capacity,const orchard_peer_binding *link,
        const orchard_rx_latch *first,const orchard_rx_latch *second,t_u32 ppm)
{
    orchard_aw_pending pending={0};
    return orchard_aw_take(&pending,a,p,capacity,link) &&
           orchard_aw_confirm(out,&pending,a,link,first,second,ppm);
}

static unsigned action_frame(t_u8 *raw,unsigned space,const orchard_peer_binding *link,
                             const t_u8 fields[77],t_u64 device,int nanos)
{
    RxPD *r=(RxPD *)raw;
    const unsigned base=Rx_PD_SIZEOF((&adapter)), offset=base+sizeof(rxpd_extra_info);
    const unsigned ies=offset+sizeof(wlan_mgmt_pkt)+16;
    assert(ies+77<=space);
    r->bss_type=MLAN_BSS_TYPE_WIFIDIRECT;
    r->rx_pkt_type=PKT_TYPE_MGMT_FRAME;
    r->flags=RXPD_FLAG_EXTRA_HEADER|RXPD_FLAG_RADIOTAP_HEADER_EXTRA;
    raw[base+__builtin_offsetof(rxpd_extra_info,flags)]=0x40;
    r->rx_info=(44<<5)|BAND_5GHZ;
    r->snr=44;
    r->nf=95;
    r->rx_pkt_offset=offset;
    r->rx_pkt_length=ies+77-offset;
    wlan_mgmt_pkt *f=(wlan_mgmt_pkt *)(raw+offset);
    f->frm_len=16+77;
    f->wlan_header.frm_ctl=0xd0;
    f->wlan_header.seq_ctl=0xabc0;
    __builtin_memset(f->wlan_header.addr4,0xcc,6);
    const t_u8 cluster[]={0,0x25,0,0xff,0x94,0x73};
    __builtin_memset(f->wlan_header.addr1,255,6);
    __builtin_memcpy(f->wlan_header.addr2,link->remote,6);
    __builtin_memcpy(f->wlan_header.addr3,cluster,6);
    const t_u8 prefix[]={127,0,23,242,8,16,0,0};
    t_u8 *action=raw+ies-16;
    __builtin_memcpy(action,prefix,sizeof(prefix));
    action[6]=nanos ? 3 : 0;
    __builtin_memset(action+8,0xff,8);
    __builtin_memcpy(raw+ies,fields,77);
    t_u8 *t=raw+base+__builtin_offsetof(rxpd_extra_info,timestamp);
    const t_u64 tick=nanos ? device : device/1000;
    __builtin_memcpy(t,&tick,8);
    store16(t+8,nanos ? 2000 : 2);
    t[10]=nanos ? 2 : 1;
    t[11]=2;
    return ies+77;
}

// Independent host checksum. The length word and the reserved address
// slot belong to NXP's in-memory layout, not the three-address MPDU.
static unsigned keep_fcs(t_u8 *raw,unsigned space,unsigned used)
{
    RxPD *r=(RxPD *)raw;
    assert(used<=space && space-used>=4 && used==(unsigned)r->rx_pkt_offset+r->rx_pkt_length);
    wlan_mgmt_pkt *frame=(wlan_mgmt_pkt *)(raw+r->rx_pkt_offset);
    assert(frame->frm_len+sizeof(*frame)==r->rx_pkt_length);
    uLong crc=crc32(0,Z_NULL,0);
    crc=crc32(crc,(const t_u8 *)&frame->wlan_header,24);
    crc=crc32(crc,(const t_u8 *)(frame+1),frame->frm_len);
    for (unsigned i=0;i<4;++i) raw[used+i]=(t_u8)(crc>>(8*i));
    frame->frm_len+=4;
    r->rx_pkt_length+=4;
    raw[Rx_PD_SIZEOF((&adapter))+__builtin_offsetof(rxpd_extra_info,flags)]=0x50;
    return used+4;
}

static unsigned retained_cases(mlan_buffer *p,const orchard_peer_binding *link,unsigned capacity)
{
    t_u8 *raw=p->pbuf+p->data_offset;
    RxPD *r=(RxPD *)raw;
    const unsigned n=p->data_len;
    p->data_len=keep_fcs(raw,capacity-p->data_offset,n);
    wlan_mgmt_pkt *f=(wlan_mgmt_pkt *)(raw+r->rx_pkt_offset);
    t_u8 *flags=raw+Rx_PD_SIZEOF((&adapter))+__builtin_offsetof(rxpd_extra_info,flags);
    t_u8 *plcp=raw+Rx_PD_SIZEOF((&adapter))+__builtin_offsetof(rxpd_extra_info,plcp_crc_failed);
    orchard_aw_pending slot={0};
    assert(orchard_aw_take(&slot,&adapter,p,capacity,link)==93 && slot.timing.home==65535);
    slot=(orchard_aw_pending){0};
    const t_u8 saved=f->wlan_header.addr4[2];
    f->wlan_header.addr4[2]^=1;
    assert(orchard_aw_take(&slot,&adapter,p,capacity,link)==93);
    f->wlan_header.addr4[2]=saved;
    slot=(orchard_aw_pending){0};
    unsigned rejected=0;
    for (unsigned i=0;i<24+93+4;++i) {
        t_u8 *byte=i<24 ? ((t_u8 *)&f->wlan_header)+i : (t_u8 *)(f+1)+(i-24);
        for (unsigned b=0;b<8;++b) {
            *byte^=(t_u8)(1u<<b);
            assert(!orchard_aw_take(&slot,&adapter,p,capacity,link) && !slot.stamp.early_ns);
            *byte^=(t_u8)(1u<<b);
            ++rejected;
        }
    }
    for (unsigned i=0;i<256;++i) for (unsigned j=0;j<256;++j) {
        *flags=(t_u8)i;
        *plcp=(t_u8)j;
        slot=(orchard_aw_pending){0};
        assert(orchard_aw_take(&slot,&adapter,p,capacity,link)==(i==0x50 && !j ? 93 : 0));
    }
    *flags=0x50;
    *plcp=0;
    slot=(orchard_aw_pending){0};
    for (unsigned i=1;i<=4;++i) {
        assert(!orchard_aw_take(&slot,&adapter,p,p->data_offset+p->data_len-i,link));
        f->frm_len=97-i;
        assert(!orchard_aw_take(&slot,&adapter,p,capacity,link));
        p->data_len-=i;
        r->rx_pkt_length-=i;
        assert(!orchard_aw_take(&slot,&adapter,p,capacity,link) && !slot.stamp.early_ns);
        p->data_len+=i;
        r->rx_pkt_length+=i;
    }
    p->data_len=n;
    r->rx_pkt_length-=4;
    *flags=0x40;
    assert(orchard_aw_take(&slot,&adapter,p,capacity,link)==93);
    return rejected;
}

static void primary_receipts(orchard_peer_binding link,const t_u8 fields[77])
{
    const t_u32 saved=adapter.rx_buf_size;
    const t_u32 original=station.curr_bss_params.bss_descriptor.channel;
    t_u8 bytes[320]={0};
    mlan_buffer p={.pbuf=bytes,.data_offset=3,.bss_index=1,.orchard_association=link.association};
    orchard_stamp(&adapter,p.orchard_rx);
    adapter.rx_buf_size=sizeof(bytes);
    t_u8 *raw=bytes+p.data_offset;
#ifdef ORCHARD_HOME_36
    const t_u8 channels[]={44,149,36};
#else
    const t_u8 channels[]={44,149};
#endif
    const unsigned count=sizeof(channels);
    unsigned accepted=0,flipped=0;
    for (unsigned i=0;i<count;++i) {
        link.channel=channels[i];
        station.curr_bss_params.bss_descriptor.channel=link.channel;
        p.data_len=action_frame(raw,sizeof(bytes)-p.data_offset,&link,fields,6000000000,1);
        RxPD *r=(RxPD *)raw;
        r->rx_info=(link.channel<<5)|BAND_5GHZ;
        t_u8 *ies=raw+p.data_len-77;
        ies[3]=ies[6]=link.channel;
        t_u8 *sequence=ies+45;
        for (unsigned j=0;j<16;++j) {
            sequence[j*2]=link.channel;
            sequence[j*2+1]=128;
        }
        orchard_aw_timing bare={0};
        assert(!orchard_aw_decode(ies,77,link.channel,&bare));
        for (unsigned rate=0;rate<256;++rate) for (unsigned format=0;format<256;++format) {
            r->rx_rate=rate;
            r->rate_info=format;
            orchard_aw_pending receipt={0};
            const unsigned ok=orchard_aw_take(&receipt,&adapter,&p,sizeof(bytes),&link);
            assert(ok==((format==0 && rate>=5 && rate<=12) ? 93 : 0));
            if (ok) {
                assert(receipt.timing.home==65535 && receipt.timing.primary_rate==rate);
                receipt.timing.primary_rate=0;
                assert(!orchard_aw_consistent(&receipt.timing,link.channel));
                ++accepted;
            } else assert(!receipt.stamp.early_ns && !receipt.timing.home);
        }
        r->rx_rate=5;
        r->rate_info=0;
        t_u8 *extra=raw+Rx_PD_SIZEOF((&adapter));
        for (unsigned flags=0;flags<256;++flags) for (unsigned plcp=0;plcp<256;++plcp) {
            extra[__builtin_offsetof(rxpd_extra_info,flags)]=flags;
            extra[__builtin_offsetof(rxpd_extra_info,plcp_crc_failed)]=plcp;
            orchard_aw_pending slot={0};
            const unsigned ok=orchard_aw_take(&slot,&adapter,&p,sizeof(bytes),&link);
            assert(ok==((flags==0x40 && !plcp) ? 93 : 0));
            assert(ok || (!slot.stamp.early_ns && !slot.timing.home));
        }
        extra[__builtin_offsetof(rxpd_extra_info,flags)]=0x40;
        extra[__builtin_offsetof(rxpd_extra_info,plcp_crc_failed)]=0;
        flipped+=retained_cases(&p,&link,sizeof(bytes));
        orchard_aw_pending rejected={0};
        r->rx_info=(link.channel<<5)|BAND_2GHZ;
        assert(!orchard_aw_take(&rejected,&adapter,&p,sizeof(bytes),&link));
        r->rx_info=((link.channel==149 ? 155 : 42)<<5)|BAND_5GHZ;
        assert(!orchard_aw_take(&rejected,&adapter,&p,sizeof(bytes),&link));
        // Only a matching primary counts, never another channel in the group.
        sequence[0]=link.channel==149 ? 153 : 48;
        sequence[3]=131;
        sequence[5]=link.channel==149 ? 125 : 115;
        r->rx_info=(link.channel<<5)|BAND_5GHZ;
        assert(orchard_aw_take(&rejected,&adapter,&p,sizeof(bytes),&link));
        assert(rejected.timing.home==0xfffc);
        assert(!orchard_aw_decode(ies,77,link.channel,&bare));
        if (link.channel==36) {
            const t_u8 sequences[][16]={
                {149,149,149,149,149,149,36,36,6,149,149,149,149,149,36,36},
                {36,36,149,0,0,0,0,36,6,36,149,36,0,0,0,36},
            };
            for (unsigned row=0;row<2;++row) {
                for (unsigned j=0;j<16;++j) {
                    const t_u8 ch=sequences[row][j];
                    sequence[2*j]=ch;
                    sequence[2*j+1]=!ch ? 0 : ch==6 ? 81 : ch==149 ? 124 : 115;
                }
                orchard_aw_pending sample={0};
                assert(orchard_aw_take(&sample,&adapter,&p,sizeof(bytes),&link)==93);
                assert(sample.timing.home==(row ? 0x8a83 : 0xc0c0));
                assert(!sample.timing.root_claim && !orchard_aw_home_next(sample.timing.home,1));
                for (unsigned primary=1;primary<=165;++primary) {
                    if (primary==36) continue;
                    station.curr_bss_params.bss_descriptor.channel=primary;
                    orchard_aw_pending wrong={0};
                    assert(!orchard_aw_take(&wrong,&adapter,&p,sizeof(bytes),&link));
                }
                station.curr_bss_params.bss_descriptor.channel=36;
            }
        }
    }
    assert(accepted==count*8 && flipped==count*968);
#ifdef ORCHARD_RX_ERP
    link.channel=6;
    station.curr_bss_params.bss_descriptor.channel=6;
    unsigned matched=0,invalid=0;
    for (unsigned retained=0;retained<2;++retained) {
        __builtin_memset(bytes,0,sizeof(bytes));
        p.data_len=action_frame(raw,sizeof(bytes)-p.data_offset,&link,fields,6000000000,1);
        RxPD *r=(RxPD *)raw;
        t_u8 *ies=raw+p.data_len-77;
        ies[3]=ies[6]=6;
        for (unsigned j=0;j<16;++j) {
            ies[45+2*j]=6;
            ies[46+2*j]=81;
        }
        if (retained) p.data_len=keep_fcs(raw,sizeof(bytes)-p.data_offset,p.data_len);
        t_u8 *extra=raw+Rx_PD_SIZEOF((&adapter));
        t_u8 *fault=retained ? raw+p.data_len-1 : extra+__builtin_offsetof(rxpd_extra_info,plcp_crc_failed);
        store16(extra+__builtin_offsetof(rxpd_extra_info,channel_flags),0xc0);
        for (unsigned pos=1;pos<=3;++pos) for (unsigned rate=5;rate<=12;++rate) {
            r->rx_rate=rate;
            extra[__builtin_offsetof(rxpd_extra_info,timestamp)+10]=(pos<<4)|2;
            for (unsigned change=0;change<5;++change) {
                orchard_aw_pending slot={0};
                r->rx_info=(change==1 ? 11u<<5 : 6u<<5)|(change==2 ? BAND_5GHZ : BAND_2GHZ);
                if (change==3) *fault^=1;
                if (change==4) extra[__builtin_offsetof(rxpd_extra_info,channel_flags)]^=0x20;
                const unsigned result=orchard_aw_take(&slot,&adapter,&p,sizeof(bytes),&link);
                if (change==3) *fault^=1;
                if (change==4) extra[__builtin_offsetof(rxpd_extra_info,channel_flags)]^=0x20;
                if (!change && (retained || pos==1)) {
                    assert(result==93 && slot.stamp.early_ns && slot.timing.home==65535);
                    ++matched;
                } else {
                    assert(!result && !slot.stamp.early_ns && !slot.timing.home);
                    ++invalid;
                }
            }
        }
    }
    assert(matched==32 && invalid==208);
    puts("ERP-OFDM: 32 accepted channel 6 observations and 208 refusals. Synthetic only.");
#endif
    station.curr_bss_params.bss_descriptor.channel=original;
    adapter.rx_buf_size=saved;
    printf("AWDL primary channel: %u rate pairs, %u legacy OFDM matches. Synthetic only.\n",65536*count,accepted);
    printf("AWDL receive integrity: %u FCS/PLCP pairs, %u clean frames. Synthetic only.\n",65536*count,count);
    printf("Retained FCS: independent zlib, %u bit flips, %u flag/PLCP pairs. Synthetic only.\n",flipped,65536*count);
}

static void narrow_stamps(void)
{
    unsigned cases=0;
    for (unsigned scale=1;scale<=1000;scale*=1000) {
        const t_u64 period=((t_u64)1<<32)*scale;
        const unsigned error=2000/scale;
        const t_u64 turns[]={1,17,(~(t_u64)0)/period-1};
        for (unsigned j=0;j<3;++j) for (int i=-4096;i<=4096;++i) {
            const t_u64 absolute=turns[j]*period-4096*scale+(unsigned)(i+4096)*scale;
            const t_u32 narrow=(t_u32)(absolute/scale);
            t_u8 raw[12]={0};
            __builtin_memcpy(raw,&narrow,4);
            store16(raw+8,error);
            raw[10]=scale==1 ? 2 : 1;
            raw[11]=3;
            orchard_rx_stamp s={0};
            assert(orchard_rx_timestamp(raw,12,&s) && s.period_ns==period);
            const t_u64 early=absolute-2000,late=absolute+2000+scale;
            orchard_rx_latch a={.device_ns=early-1,.period_ns=period,.clock_generation=7};
            orchard_rx_latch b={.device_ns=late+1,.period_ns=period,.clock_generation=7};
            orchard_rx_stamp copy=s;
            assert(orchard_rx_extend(&copy,&a,&b));
            assert(copy.early_ns==early && copy.late_ns==late && !copy.period_ns);
            ++a.device_ns;
            assert(!orchard_rx_extend(&s,&a,&b));
            --a.device_ns;
            --b.device_ns;
            assert(!orchard_rx_extend(&s,&a,&b));
            ++b.device_ns;
            ++b.clock_generation;
            assert(!orchard_rx_extend(&s,&a,&b));
            b.clock_generation=a.clock_generation=0;
            assert(!orchard_rx_extend(&s,&a,&b));
            b.clock_generation=a.clock_generation=7;
            b.period_ns=0;
            assert(!orchard_rx_extend(&s,&a,&b));
            b.period_ns=period;
            b.device_ns=a.device_ns+131072001;
            assert(!orchard_rx_extend(&s,&a,&b));
            raw[4]=1;
            assert(!orchard_rx_timestamp(raw,12,&s));
            ++cases;
        }
    }
    assert(cases==49158);
    puts("RX clock: 49158 narrow timestamps, wraps and invalid brackets checked. No hardware.");
}

static void arrived(orchard_aw_observation *out, const orchard_peer_binding *link,
                    const t_u8 fields[77], t_u64 tsf, int nanos)
{
    t_u8 bytes[320]={0};
    mlan_buffer p={.pbuf=bytes,.data_offset=3,.bss_index=1,.orchard_association=link->association};
    orchard_stamp(&adapter,p.orchard_rx);
    const t_u32 saved=adapter.rx_buf_size;
    adapter.rx_buf_size=sizeof(bytes);
    t_u8 *raw=bytes+p.data_offset;
    const t_u64 device=(tsf+7654321)*1000;
    p.data_len=action_frame(raw,sizeof(bytes)-p.data_offset,link,fields,device,nanos);
    RxPD *r=(RxPD *)raw;
    const unsigned base=Rx_PD_SIZEOF((&adapter)),offset=r->rx_pkt_offset,ies=p.data_len-77;
    wlan_mgmt_pkt *f=(wlan_mgmt_pkt *)(raw+offset);
    t_u8 *action=raw+ies-16;
    t_u8 *t=raw+base+__builtin_offsetof(rxpd_extra_info,timestamp);
    orchard_rx_latch l={*link,device-10000000,tsf-10001,tsf-9999,0,0};
    orchard_rx_latch h={*link,device+100000,tsf+99,tsf+101,0,0};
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
        const int narrow=(nanos ? device : device/1000)<=0xffffffffu;
        const int flags=(i>>8)==2 || ((i>>8)==3 && narrow);
        assert(orchard_rx_timestamp(t,12,&stamp)==
               (flags && ((i&255)==2 || (!nanos && (i&255)==1))));
    }
    t[10]=units;
    t[11]=2;
    for (unsigned i=0;i<p.data_len+p.data_offset;++i)
        assert(!orchard_rx_evidence(&adapter,&p,i,link,&stamp));
    // Keep the descriptor, body and buffer lengths mutually consistent.
    // No shorter envelope can supply both required timing fields.
    for (unsigned i=0;i<16+77;++i) {
        orchard_aw_observation unused={.late=17};
        f->frm_len=i;
        r->rx_pkt_length=sizeof(*f)+i;
        p.data_len=offset+r->rx_pkt_length;
        assert(!orchard_aw_receive_time(&unused,&adapter,&p,sizeof(bytes),link,&l,&h,100));
        assert(unused.late==17 && !unused.early);
    }
    f->frm_len=16+77;
    p.data_len=ies+77;
    r->rx_pkt_length=p.data_len-offset;
    for (unsigned byte=0;byte<8;++byte) {
        const t_u8 old=action[byte];
        for (unsigned value=0;value<256;++value) {
            action[byte]=value;
            const int valid=byte==6 ? value==0 || value==3 : value==old;
            orchard_aw_observation check={.late=17};
            assert(orchard_aw_receive_time(&check,&adapter,&p,sizeof(bytes),link,&l,&h,100)==valid);
            if (!valid) assert(check.late==17 && !check.early);
        }
        action[byte]=old;
    }
    const unsigned errors=31;
    for (unsigned fault=0;fault<errors;++fault) {
        t_u8 copy[sizeof(bytes)];
        __builtin_memcpy(copy,bytes,sizeof(copy));
        orchard_rx_latch x=l,y=h;
        mlan_buffer trial=p;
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
        case 21: ++f->wlan_header.addr1[2]; break;
        case 22: trial.bss_index=0; break;
        case 23: trial.data_offset=~(t_u32)0; break;
        case 24: ++f->wlan_header.addr3[2]; break;
        case 25: ++f->wlan_header.seq_ctl; break;
        case 26: f->wlan_header.frm_ctl|=0x400; break;
        case 27: f->wlan_header.frm_ctl|=0x100; break;
        case 28: r->flags|=RXPD_FLAG_UCAST_PKT; break;
        case 29: __builtin_memcpy(f->wlan_header.addr1,link->local,6); break;
        case 30: f->wlan_header.frm_ctl|=0x4000; break;
        }
        orchard_aw_observation unused={.late=17};
        assert(!orchard_aw_receive_time(&unused,&adapter,&trial,sizeof(bytes),link,&x,&y,100));
        assert(unused.late==17 && !unused.early);
        __builtin_memcpy(bytes,copy,sizeof(bytes));
    }
    assert(orchard_aw_receive_time(out,&adapter,&p,sizeof(bytes),link,&l,&h,100));
    assert(out->early<=tsf-3 && out->late>=tsf+3 && out->late-out->early<20);
    orchard_aw_observation again={0};
    __builtin_memset(action+8,0,8);
    assert(orchard_aw_receive_time(&again,&adapter,&p,sizeof(bytes),link,&l,&h,100));
    assert(again.early==out->early && again.late==out->late && again.confirmed==out->confirmed);
    adapter.rx_buf_size=saved;
}
