// SPDX-License-Identifier: GPL-2.0-only
// Compiled with the extended station build's actual mlan_pcie.c.
#include "peer_ingress.inc"

static void receipt_ring(void)
{
    reset_station();
    ingress.normal=1;
    adapter.callbacks.orchard_rx_owner=owner;
    ingress_setup();
    const unsigned base=Rx_PD_SIZEOF((&adapter));
    t_u64 expected=0;
    unsigned frames=256,delivered=0;
#ifdef ORCHARD_ROLE_SURVEY
    frames+=256;
#endif
    for (unsigned n=0;n<frames;++n) {
        if (n==1) assert(orchard_tsf_arm(&clock_trial,clock_generation,now));
        mlan_buffer *p=card.rx_buf_list[n%RingSize];
        t_u8 *header=rx_device_bytes(p);
        __builtin_memset(header,0,RxBytes);
        const unsigned offset=base+((n%4)>=2 ? sizeof(rxpd_extra_info) : 0);
        store16(header,PCIE_INTF_HEADER_LEN+offset+70);
        store16(header+2,MLAN_TYPE_DATA);
        RxPD *pd=(RxPD *)(header+PCIE_INTF_HEADER_LEN);
        pd->bss_type=MLAN_BSS_TYPE_STA;
        pd->rx_pkt_length=70;
        pd->rx_pkt_offset=offset;
        pd->rx_info=(44<<5)|BAND_5GHZ;
        pd->flags=RXPD_FLAG_UCAST_PKT;
        if (n%4==1) pd->toa_tod_tstamps=7;
        if (n%4>=2) {
            pd->flags|=RXPD_FLAG_EXTRA_HEADER|RXPD_FLAG_RADIOTAP_HEADER_EXTRA;
            t_u8 *stamp=(t_u8 *)pd+base+__builtin_offsetof(rxpd_extra_info,timestamp);
            stamp[0]=200; stamp[8]=1; stamp[10]=2; stamp[11]=n%4;
        }
        t_u8 *frame=(t_u8 *)pd+offset;
        __builtin_memcpy(frame,station.curr_addr,6);
        __builtin_memcpy(frame+6,station.curr_bss_params.bss_descriptor.mac_address,6);
        frame[12]=0x86; frame[13]=0xdd; frame[14]=0x60;
        frame[19]=16; frame[20]=59; frame[21]=255;
        __builtin_memset(frame+54,n,16);
        __builtin_memcpy(ingress.output,frame,70);
#ifdef ORCHARD_ROLE_SURVEY
        const unsigned fault=n<256 ? 0 : n%8;
        switch (fault) {
        case 1: survey.verified=0; break;
        case 2: pd->bss_type=MLAN_BSS_TYPE_WIFIDIRECT; break;
        case 3: pd->bss_type=MLAN_BSS_TYPE_UAP; break;
        case 4: pd->bss_num=1; break;
        }
#else
        const unsigned fault=0;
#endif
        assert(queue_buffer(p)==p);
#ifdef ORCHARD_ROLE_SURVEY
        switch (fault) {
        case 1: survey.verified=1; break;
        case 5: ++p->orchard_station_epoch[0]; break;
        case 6: survey.cancelled=1; break;
        case 7: ++p->orchard_station_epoch[1]; break;
        }
#endif
        if (n && n<=128) {
            const unsigned bins[]={ORCHARD_RX_PLAIN,ORCHARD_RX_PAIR,ORCHARD_RX_WIDE,ORCHARD_RX_NARROW};
            expected+=(t_u64)1<<(8*bins[n%4]);
            if (n==128) expected|=ORCHARD_RX_CLOSED;
        }
        assert(clock_trial.observations==expected);
        t_u8 count=1;
        assert(mlan_rx_process(&adapter,&count)==MLAN_STATUS_SUCCESS && count==1);
        assert(!locked && !ingress.detached && ingress.spare==p && !adapter.rx_pkts_queued);
        if (!fault) ++delivered;
        if (ingress.received!=delivered)
            fprintf(stderr,"Unexpected delivery at frame %u, variant %u: got %u, expected %u\n",
                    n,fault,ingress.received,delivered);
        assert(ingress.released==n+1 && ingress.received==delivered && clock_trial.observations==expected);
#ifdef ORCHARD_ROLE_SURVEY
        survey.cancelled=0;
#endif
    }
#ifdef ORCHARD_ROLE_SURVEY
    assert(delivered==288 && ingress.released==512);
    puts("Two-role receive: 288 station deliveries, 224 rejects and 512 releases.");
#endif
    for (unsigned i=0;i<RingSize;++i) {
        const mlan_buffer *p=card.rx_buf_list[i];
        assert(station_test_unmap(p->pbuf+p->data_offset,p->buf_pa,RxBytes,PCI_DMA_FROMDEVICE));
        card.rx_buf_list[i]=NULL;
    }
    station_test_drained(0,ingress.progressed,RingSize);
}
static unsigned observations;
static t_void *stale_owner(t_void *value,t_u32 *generation)
{
    if (++observations==2) ++clock_generation;
    return owner(value,generation);
}

static void receipt_tests(void)
{
    for (unsigned mesh=0;mesh<2;++mesh) {
        reset_station();
        adapter.fw_cap_ext=mesh ? FW_CAPINFO_EASY_MESH : 0;
        const unsigned base=Rx_PD_SIZEOF((&adapter));
        assert(base==(mesh ? 48 : 40));
        const unsigned offset=base+sizeof(rxpd_extra_info);
        t_u8 storage[PCIE_INTF_HEADER_LEN+sizeof(RxPD)+sizeof(rxpd_extra_info)+14]={0};
        t_u8 *raw=storage+PCIE_INTF_HEADER_LEN;
        RxPD *r=(RxPD *)raw;
        r->bss_type=MLAN_BSS_TYPE_STA;
        store16(raw+2,14);
        store16(raw+4,base);
        assert(orchard_rx_kind(raw,base+14,base)==ORCHARD_RX_PLAIN);
        raw[__builtin_offsetof(RxPD,toa_tod_tstamps)+7]=7;
        assert(orchard_rx_kind(raw,base+14,base)==ORCHARD_RX_PAIR);
        r->flags=RXPD_FLAG_EXTRA_HEADER;
        assert(orchard_rx_kind(raw,base+14,base)==ORCHARD_RX_PARTIAL);
        r->flags|=RXPD_FLAG_RADIOTAP_HEADER_EXTRA;
        for (unsigned i=base;i<offset;++i) {
            store16(raw+4,i);
            assert(orchard_rx_kind(raw,i+14,base)==ORCHARD_RX_PARTIAL);
        }
        store16(raw+4,offset);
        assert(orchard_rx_kind(raw,offset+14,base)==ORCHARD_RX_INVALID);
        t_u8 *stamp=raw+base+__builtin_offsetof(rxpd_extra_info,timestamp);
        stamp[0]=100; stamp[8]=2; stamp[10]=1; stamp[11]=2;
        assert(orchard_rx_kind(raw,offset+14,base)==ORCHARD_RX_WIDE);
        r->flags|=RXPD_FLAG_UCAST_PKT;
        stamp[11]=3;
        assert(orchard_rx_kind(raw,offset+14,base)==ORCHARD_RX_NARROW);
        for (unsigned i=0;i<offset+14;++i)
            assert(orchard_rx_kind(raw,i,base)==ORCHARD_RX_LAYOUT);
        for (unsigned i=0;i<256;++i) {
            /* The packet itself must not influence the category. */
            __builtin_memset(raw+offset,i,14);
            assert(orchard_rx_kind(raw,offset+14,base)==ORCHARD_RX_NARROW);
        }
        mlan_buffer packet={0};
        packet.pbuf=storage;
        packet.data_offset=PCIE_INTF_HEADER_LEN;
        packet.data_len=offset+14;
        adapter.rx_buf_size=sizeof(storage);
        adapter.callbacks.orchard_rx_owner=owner;
        orchard_rx_observe(&adapter,&packet,MLAN_TYPE_DATA);
        assert(!clock_trial.observations && orchard_tsf_arm(&clock_trial,clock_generation,now));
        orchard_rx_observe(&adapter,&packet,MLAN_TYPE_CMD);
        adapter.enable_net_mon=1;
        orchard_rx_observe(&adapter,&packet,MLAN_TYPE_DATA);
        adapter.enable_net_mon=0;
        adapter.callbacks.orchard_rx_owner=stale_owner;
        observations=0;
        orchard_rx_observe(&adapter,&packet,MLAN_TYPE_DATA);
        assert(!clock_trial.observations && observations==2);
        adapter.callbacks.orchard_rx_owner=owner;
        --clock_generation;
        for (unsigned i=0;i<400;++i) orchard_rx_observe(&adapter,&packet,MLAN_TYPE_DATA);
        assert(clock_trial.observations==(ORCHARD_RX_CLOSED|((t_u64)128<<40)));
        assert(packet.pbuf==storage && packet.data_len==offset+14);
        clock_trial.observations=0;
        now=clock_trial.armed+1999999998;
        orchard_rx_observe(&adapter,&packet,MLAN_TYPE_DATA);
        assert(clock_trial.observations==((t_u64)1<<40));
        orchard_rx_observe(&adapter,&packet,MLAN_TYPE_DATA);
        assert(clock_trial.observations==(ORCHARD_RX_CLOSED|((t_u64)1<<40)));
    }
    receipt_ring();
    puts("Station descriptor survey: 40/48 byte headers, seven categories, expiry, cap and rejoin. Synthetic only.");
}
