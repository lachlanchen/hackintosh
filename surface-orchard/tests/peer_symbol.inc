// SPDX-License-Identifier: GPL-2.0-only
// Raw clock margin checks. This stage receives an already checked body.
static void symbol_band(unsigned primary)
{
    const int erp=primary==6;
    const unsigned expected=erp ? 0xc0 : 0x140;
    const unsigned other=erp ? 44 : 6,alternate=erp ? 6 : 149;
    RxPD desc={0};
    t_u8 extra[sizeof(rxpd_extra_info)]={0};
    t_u8 *flags=extra+__builtin_offsetof(rxpd_extra_info,flags);
    t_u8 *channel=extra+__builtin_offsetof(rxpd_extra_info,channel_flags);
    t_u8 *time=extra+__builtin_offsetof(rxpd_extra_info,timestamp);
    const unsigned rates[]={12,18,24,36,48,72,96,108}; // half Mbps
    unsigned verified=0,refused=0;
    *flags=0x50;
    store16(channel,expected);
    for (unsigned i=0;i<8;++i) {
        desc.rx_rate=5+i;
        for (unsigned fields=1;fields<=OrchardMgmtFields;++fields) {
            // Fill whole OFDM symbols until every service, payload,
            // FCS and tail bit has been accounted for.
            const unsigned length=24+16+fields+4;
            unsigned duration=0;
            while (duration*rates[i]<2*(16+8*length+6)) duration+=4;
            if (erp) duration+=6;
            for (unsigned j=0;j<4;++j) {
                const unsigned unit=(j&1) ? 1 : 2,scale=(j&1) ? 1000 : 1;
                const t_u64 period=j<2 ? 0 : ((t_u64)1<<32)*scale;
                const t_u64 edge=period ? period*3+scale*(fields%3)-scale : 6000000000;
                const t_u64 tick=(period ? edge%period : edge)/scale;
                __builtin_memcpy(time,&tick,8);
                store16(time+8,2000/scale);
                time[11]=period ? 3 : 2;
                for (unsigned pos=1;pos<=3;++pos) {
                    time[10]=(pos<<4)|unit;
                    const t_u64 low=edge-2000-(pos==1 ? 0 : (duration+1)*1000);
                    const t_u64 high=edge+2000+scale+(pos==1 ? 25000 : 0);
                    orchard_rx_stamp stamp={7,8,0};
                    if (high-low>1000000) {
                        assert(!orchard_aw_stamp(&desc,extra,primary,16+fields,&stamp));
                        assert(stamp.early_ns==7 && stamp.late_ns==8 && !stamp.period_ns);
                        ++refused;
                        continue;
                    }
                    assert(orchard_aw_stamp(&desc,extra,primary,16+fields,&stamp));
                    assert(stamp.period_ns==period && (!period || stamp.early_ns<=period));
                    orchard_rx_latch a={.device_ns=low,.period_ns=period,.clock_generation=9};
                    orchard_rx_latch b={.device_ns=high+1,.period_ns=period,.clock_generation=9};
                    assert(!orchard_rx_extend(&stamp,&a,&b));
                    --a.device_ns;
                    --b.device_ns;
                    assert(!orchard_rx_extend(&stamp,&a,&b));
                    ++b.device_ns;
                    assert(orchard_rx_extend(&stamp,&a,&b));
                    assert(stamp.early_ns==low && stamp.late_ns==high && !stamp.period_ns);
                    ++verified;
                }
            }
        }
    }
    assert(refused && verified+refused==196608);

    const t_u64 middle=1000000000;
    __builtin_memcpy(time,&middle,8);
    store16(time+8,1);
    orchard_rx_stamp s={0};
    for (unsigned i=0;i<65536;++i) {
        store16(time+10,i);
        unsigned u=i&15,position=(i>>4)&15,mode=i>>8;
        assert(orchard_aw_stamp(&desc,extra,alternate,93,&s)==
               ((u==1 || u==2) && position<=3 && (mode==2 || mode==3)));
    }
    time[11]=2;
    for (unsigned pos=1;pos<=3;++pos) {
        time[10]=(pos<<4)|2;
        for (unsigned i=0;i<65536;++i) {
            store16(channel,i);
            assert(orchard_aw_stamp(&desc,extra,alternate,93,&s)==(i==expected));
#ifndef ORCHARD_RX_ERP
            assert(!orchard_aw_stamp(&desc,extra,6,93,&s));
#endif
        }
        store16(channel,expected);
        for (unsigned i=0;i<65536;++i) {
            desc.rx_rate=i&255;
            desc.rate_info=i>>8;
            assert(orchard_aw_stamp(&desc,extra,alternate,93,&s)==(i>=5 && i<=12));
        }
        desc.rx_rate=12;
        desc.rate_info=0;
        for (t_u8 *p=channel+2;p<time;++p) {
            *p=1;
            assert(!orchard_aw_stamp(&desc,extra,alternate,93,&s));
            *p=0;
        }
        assert(!orchard_aw_stamp(&desc,extra,other,93,&s));
        assert(!orchard_aw_stamp(&desc,extra,alternate,16,&s));
        assert(!orchard_aw_stamp(&desc,extra,alternate,2065,&s));
        *flags=0x40;
        assert(orchard_aw_stamp(&desc,extra,alternate,93,&s)==(pos==1));
        *flags=0x50;
    }
    time[10]=0x12;
    const t_u64 last=~(t_u64)0-1000;
    __builtin_memcpy(time,&last,8);
    assert(!orchard_aw_stamp(&desc,extra,primary,93,&s));
    const t_u64 first=1000;
    __builtin_memcpy(time,&first,8);
    time[10]=0x22;
    assert(!orchard_aw_stamp(&desc,extra,primary,93,&s));
    printf("AWDL PHY positions on %u: 196608 length and clock cases, %u inside, %u too wide. Synthetic only.\n",
           primary,verified,refused);
}

static void symbol_times(void)
{
    symbol_band(44);
#ifdef ORCHARD_RX_ERP
    symbol_band(6);
#endif
}
