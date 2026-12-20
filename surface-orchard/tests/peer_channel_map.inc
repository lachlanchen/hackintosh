// SPDX-License-Identifier: GPL-2.0-only
#include "PeerChannelMap.h"

static t_u32 map_wire(t_u8 *p,t_u8 sender,t_u8 channel,int reverse,t_u8 station_ch)
{
    const t_u8 header[]={52,0,3,0,0x6a,0,0,sender,0xb7,1,40,0,1,0};
    const t_u8 home[]={0xb8,1,15,0,8,50,1,station_ch,0x78,0x56,0x34,0x12,0,0,0,0,0,1,0};
    const t_u8 peer[]={0xb8,1,15,0,3,50,channel>14,channel,0x80,0x3e,0,0,0,0,0,0,0,1,0x20};
    __builtin_memcpy(p,header,14);
    __builtin_memcpy(p+14,reverse ? peer : home,19);
    __builtin_memcpy(p+33,reverse ? home : peer,19);
    return orchard_map_u32(p+4);
}

static void map_grammar(void)
{
    t_u8 storage[54]={0},*p=storage+1;
    orchard_channel_map m;
    for (unsigned i=0;i<2;++i) for (unsigned j=0;j<2;++j) {
        const t_u8 peer[]={6,44,149,48};
        for (unsigned k=0;k<4;++k) {
            t_u32 cause=map_wire(p,2*i,peer[k],j,36);
            assert(orchard_map_decode(p,52,cause,36,&m)==(k==3 ? ORCHARD_MAP_SPLIT : ORCHARD_MAP_DISCOVERY));
            assert(m.station==36 && m.peer==peer[k] && m.station_us==0x12345678 && m.peer_us==16000);
            assert(orchard_map_decode(p,52,cause,44,&m)==ORCHARD_MAP_STALE);
            assert(!m.peer && !m.station && !m.station_us && !m.peer_us);
            for (unsigned size=0;size<54;++size) if (size!=52)
                assert(orchard_map_decode(p,size,cause,36,&m)==ORCHARD_MAP_UNKNOWN);
        }
    }
    const t_u32 cause=map_wire(p,0,6,0,36);
    for (unsigned i=0;i<65536;++i) {
        p[10]=(t_u8)i;
        p[11]=(t_u8)(i>>8);
        assert(orchard_map_decode(p,52,cause,36,&m)==(i==40 ? ORCHARD_MAP_DISCOVERY : ORCHARD_MAP_UNKNOWN));
    }
    for (unsigned off=0;off<52;++off) {
        map_wire(p,0,6,0,36);
        if (off==18 || off==19 || off==30 || off==37 || off==38 || off==49 ||
            (off>=22 && off<26) || (off>=41 && off<45)) continue;
        p[off]^=1;
        if (off==40) {
            assert(orchard_map_decode(p,52,cause,36,&m)==ORCHARD_MAP_SPLIT && m.peer==7);
            continue;
        }
        assert(orchard_map_decode(p,52,cause,36,&m)!=ORCHARD_MAP_DISCOVERY);
        assert(!m.peer && !m.station);
    }
    map_wire(p,0,6,0,36);
    p[37]=p[18];
    assert(orchard_map_decode(p,52,cause,36,&m)==ORCHARD_MAP_UNKNOWN);
    p[37]=3;
    p[39]=8;
    assert(orchard_map_decode(p,52,cause,36,&m)==ORCHARD_MAP_SPLIT);
    p[39]=0;
    p[51]=0;
    assert(orchard_map_decode(p,52,cause,36,&m)==ORCHARD_MAP_UNKNOWN);
    p[0]=14;
    p[10]=2;
    p[12]=0;
    assert(orchard_map_decode(p,14,cause,36,&m)==ORCHARD_MAP_STOPPED && !m.station);
    assert(orchard_map_decode(NULL,14,cause,36,&m)==ORCHARD_MAP_UNKNOWN);
    assert(orchard_map_decode(p,14,cause,36,NULL)==ORCHARD_MAP_UNKNOWN);
}

static t_u8 event_memory[MAX_EVENT_SIZE+1];
static mlan_buffer event_slot;
static unsigned map_receipts,map_dispatches,map_releases;
static mlan_status map_read(t_void *c,t_u32 reg,t_u32 *outptr)
{
    assert(c==&adapter && reg==card.reg->reg_evtbd_rdptr);
    *outptr=1;
    return MLAN_STATUS_SUCCESS;
}
static mlan_status map_receive(t_void *c,t_u8 *p,t_u64 token,t_u32 len,t_u32 dir)
{
    assert(c==&adapter && p==event_memory+1 && token==3 && len==MAX_EVENT_SIZE &&
           dir==PCI_DMA_FROMDEVICE && !locked);
    ++map_receipts;
    return MLAN_STATUS_SUCCESS;
}
static mlan_status map_dispatch(t_void *priv)
{
    assert(priv==adapter.priv[event_slot.bss_index] && !locked && map_receipts==map_dispatches+1);
    assert(adapter.event_cause==EVENT_MULTI_CHAN_INFO && event_memory[8]==0);
    ++map_dispatches;
    return wlan_handle_event_multi_chan_info(priv,&event_slot);
}
static mlan_status map_release(mlan_adapter *a,mlan_buffer *b,mlan_status status)
{
    assert(a==&adapter && b==&event_slot && status==MLAN_STATUS_SUCCESS && !locked &&
           map_dispatches==map_releases+1);
    ++map_releases;
    a->pmlan_buffer_event=NULL;
    a->event_received=MFALSE;
    a->event_cause=0;
    return MLAN_STATUS_SUCCESS;
}

static void map_receipt_ring(unsigned shared,unsigned enabled)
{
    policy_start(shared);
    assert(!adapter.orchard_policy.receipts);
    policy_queue(enabled);
    assert(adapter.orchard_policy.receipts==ORCHARD_MAP_ARMED);
    assert(!orchard_host_map_receipts(&adapter) && !orchard_host_map_receipts(NULL));
    __builtin_memset(&ingress,0,sizeof(ingress));
    ingress.normal=1;
    ingress_setup();
    adapter.callbacks.orchard_receive=rx_complete;
    adapter.callbacks.moal_get_boot_ktime=continuous;
    const unsigned base=Rx_PD_SIZEOF((&adapter));
    t_u64 expected=ORCHARD_MAP_ARMED;
    for (unsigned n=0;n<256;++n) {
        mlan_buffer *p=card.rx_buf_list[n%RingSize];
        t_u8 *header=rx_device_bytes(p);
        __builtin_memset(header,0,RxBytes);
        const unsigned kind=n%ORCHARD_MAP_BINS;
        const unsigned offset=base+(kind>=ORCHARD_MAP_INVALID ? sizeof(rxpd_extra_info) : 0);
        store16(header,PCIE_INTF_HEADER_LEN+offset+70);
        store16(header+2,MLAN_TYPE_DATA);
        RxPD *pd=(RxPD *)(header+PCIE_INTF_HEADER_LEN);
        pd->rx_pkt_length=70;
        pd->rx_pkt_offset=offset;
        pd->rx_info=((kind==ORCHARD_MAP_OTHER ? 40 : TestStationHome)<<5)|BAND_5GHZ;
        pd->flags=RXPD_FLAG_UCAST_PKT;
        if (kind==ORCHARD_MAP_BASE_PAIR) pd->toa_tod_tstamps=7;
        if (kind==ORCHARD_MAP_PARTIAL) pd->flags|=RXPD_FLAG_EXTRA_HEADER;
        if (kind>=ORCHARD_MAP_INVALID) {
            pd->flags|=RXPD_FLAG_EXTRA_HEADER|RXPD_FLAG_RADIOTAP_HEADER_EXTRA;
            t_u8 *stamp=(t_u8 *)pd+base+__builtin_offsetof(rxpd_extra_info,timestamp);
            stamp[0]=200; stamp[8]=1; stamp[10]=2;
            stamp[11]=kind==ORCHARD_MAP_INVALID ? 0 : kind==ORCHARD_MAP_NARROW ? 3 : 2;
        }
        t_u8 *frame=(t_u8 *)pd+offset;
        __builtin_memcpy(frame,station.curr_addr,6);
        frame[6]=2; frame[11]=7; frame[12]=0x86; frame[13]=0xdd;
        frame[14]=0x60; frame[19]=16; frame[20]=59; frame[21]=255;
        __builtin_memset(frame+54,n,16);
        __builtin_memcpy(ingress.output,frame,70);
        assert(queue_buffer(p)==p);
        assert(!__builtin_memcmp(ingress.output,frame,70));
        if (n<128) expected+=(t_u64)1<<(8*kind);
        if (n==127) expected|=ORCHARD_MAP_DONE;
        assert(adapter.orchard_policy.receipts==expected);
        assert(orchard_host_map_receipts(&adapter)==(n>=127 ? expected : 0));
        t_u8 count=1;
        assert(mlan_rx_process(&adapter,&count)==MLAN_STATUS_SUCCESS && count==1);
        assert(!locked && !ingress.detached && ingress.spare==p && !adapter.rx_pkts_queued);
        assert(ingress.received==n+1 && ingress.released==n+1);
    }
}

static void map_receipt_cases(void)
{
    for (unsigned shared=0;shared<2;++shared) for (unsigned on=0;on<2;++on)
        map_receipt_ring(shared,on);
    for (unsigned fault=0;fault<5;++fault) {
        policy_start(0);
        policy_queue(1);
        t_u64 bins=0;
        const t_u64 start=adapter.orchard_policy.sample_start;
        now=start+1999999999;
        assert(orchard_map_window(&adapter,&bins));
        switch (fault) {
        case 0: ++now; break;
        case 1: now=start-1; break;
        case 2: orchard_association_changed(&station); break;
        case 3: orchard_retire(adapter.priv[1]); break;
        case 4: adapter.callbacks.moal_get_boot_ktime=NULL; break;
        }
        orchard_map_turn(&adapter);
        const t_u64 expected=ORCHARD_MAP_ARMED|ORCHARD_MAP_DONE|(fault ? ORCHARD_MAP_ABORT : 0);
        assert(orchard_host_map_receipts(&adapter)==expected);
        now=start+100;
        assert(!orchard_map_window(&adapter,&bins) && bins==expected);
    }
    puts("Paired receipts: 1024 station packets delivered, 512 descriptors counted, 5 one-way closes.");
}

static void map_queues(void)
{
    map_grammar();
    assert(!orchard_host_map_history(NULL));
    for (unsigned shared=0;shared<2;++shared) for (unsigned sender=0;sender<2;++sender)
    for (unsigned test=0;test<10;++test) {
        policy_start(shared);
        assert(!orchard_host_map_history(&adapter));
        mlan_pcie_evt_buf desc={0};
        event_slot=(mlan_buffer){.pbuf=event_memory,.total_pcie_buf_len=sizeof(event_memory),
            .buf_pa=3,.data_offset=1,.data_len=MAX_EVENT_SIZE};
        card.evtbd_ring[0]=(t_u8 *)&desc;
        card.evt_buf_list[0]=&event_slot;
        adapter.callbacks.moal_read_reg=map_read;
        adapter.callbacks.orchard_receive=map_receive;
        adapter.pmlan_event_lock=&locked;
        adapter.ops.event_complete=map_release;
        adapter.priv[0]->ops.process_event=adapter.priv[1]->ops.process_event=map_dispatch;
        const t_u32 cause=map_wire(event_memory+1,sender*2,test==1 ? 40 : 6,shared,TestStationHome);
        adapter.mlan_processing=MTRUE;
        assert(wlan_pcie_process_event_ready(&adapter)==MLAN_STATUS_SUCCESS);
        assert(!card.evt_buf_list[0] && adapter.event_received && adapter.event_cause==cause &&
               event_slot.orchard_association==orchard_association(&adapter) &&
               event_slot.data_offset==5 && event_slot.data_len==48);
        switch (test) {
        case 2: orchard_association_changed(&station); break;
        case 3: event_slot.orchard_rx[1]+=2; break;
        case 4: orchard_secondary_cancel(&startup); break;
        case 5: station.curr_bss_params.bss_descriptor.channel=44; break;
        case 6: station.port_open=MFALSE; break;
        case 7: adapter.scan_processing=MTRUE; break;
        case 8: event_slot.orchard_rx[0]+=2; break;
        case 9: event_slot.total_pcie_buf_len=52; break;
        }
        unsigned expected=test==0 ? ORCHARD_MAP_DISCOVERY : test==1 ? ORCHARD_MAP_SPLIT :
                          test==9 ? ORCHARD_MAP_UNKNOWN : ORCHARD_MAP_STALE;
        assert(orchard_map_event(&adapter,&event_slot,cause)==expected);
        assert(wlan_process_event(&adapter)==MLAN_STATUS_SUCCESS);
        assert(event_slot.bss_index==sender && adapter.mc_status==1 && !adapter.event_received);
#ifdef ORCHARD_VISIT_REHEARSAL
        assert(!adapter.orchard_policy.visit.expired);
#endif
        assert(orchard_host_map_history(&adapter)==expected && !writes && !mapped && !timer && !locked);
        assert(!adapter.curr_cmd && orchard_host_policy_phase(&adapter)==ORCHARD_POLICY_REQUESTED);
        orchard_map_history(&adapter,NULL,EVENT_PORT_RELEASE);
        assert(orchard_host_map_history(&adapter)==expected);
        orchard_map_history(&adapter,NULL,cause);
        assert(orchard_host_map_history(&adapter)==(expected|ORCHARD_MAP_UNKNOWN));
        adapter.mlan_processing=MFALSE;
    }
    assert(map_receipts==40 && map_dispatches==40 && map_releases==40);
    map_receipt_cases();
    puts("Channel map: 65536 outer lengths, 40 PCIe queue events, 40 dispatches and releases, no writes.");
}
