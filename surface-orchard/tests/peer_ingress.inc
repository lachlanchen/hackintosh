// SPDX-License-Identifier: GPL-2.0-only
// Exercise wlan_pcie_process_recv_data through MLAN's STA path. No card,
// peer discovery or network endpoint. Binding-12 uses a host-only DMA pool.
#ifdef ORCHARD_STATION_RING
#include "station_ring.h"
enum { RxBytes=MLAN_RX_DATA_BUF_SIZE_4K };
#else
enum { RxBytes=2048 };
#endif
enum { RingSize=MAX_TXRX_BD, Storage=RxBytes+DMA_ALIGNMENT+MLAN_RX_HEADER_LEN };
static struct {
    mlan_buffer buffers[RingSize+1], *spare, *detached;
    mlan_pcie_data_buf descriptors[RingSize];
    t_u8 memory[RingSize+1][Storage] __attribute__((aligned(DMA_ALIGNMENT)));
    t_u8 output[OrchardInMax];
    t_u32 progressed,received,released,accepted,write_count,checks;
    t_u64 clock[3];
    unsigned limit,clock_fault;
#ifndef ORCHARD_STATION_TIMEBASE
    const orchard_peer_binding *link;
    orchard_aw_pending pending;
    unsigned sampled;
#endif
    int normal;
} ingress;

static t_u32 ring_position(unsigned count)
{
    return count%RingSize | (((count/RingSize)&1) ? card.reg->txrx_rw_ptr_rollover_ind : 0);
}

static mlan_status rx_allocate(void *ctx,t_u32 bytes,mlan_buffer **packet)
{
    assert(ctx==&adapter && ingress.spare && bytes==Storage);
    mlan_buffer *p=ingress.spare;
    const unsigned index=(unsigned)(p-ingress.buffers);
    assert(index<=RingSize);
    *p=(mlan_buffer){.pbuf=ingress.memory[index],.total_pcie_buf_len=bytes};
    *packet=p;
    ingress.spare=NULL;
    return MLAN_STATUS_SUCCESS;
}

static mlan_status rx_map(void *ctx,t_u8 *memory,t_u64 *token,t_u32 n,t_u32 dir)
{
    assert(ctx==&adapter && n==RxBytes && dir==PCI_DMA_FROMDEVICE);
    for (unsigned i=0;i<=RingSize;++i) {
        const mlan_buffer *p=&ingress.buffers[i];
        if (token!=&p->buf_pa) continue;
        assert(memory==p->pbuf+p->data_offset && (t_ptr)memory%DMA_ALIGNMENT==0);
#ifdef ORCHARD_STATION_RING
        *token=station_test_map(memory,n,dir);
#else
        *token=i+1;
#endif
        return MLAN_STATUS_SUCCESS;
    }
    assert(0);
    return MLAN_STATUS_FAILURE;
}

static mlan_status rx_complete(void *ctx,t_u8 *memory,t_u64 token,t_u32 n,t_u32 dir)
{
    assert(ctx==&adapter && n==RxBytes && dir==PCI_DMA_FROMDEVICE);
    assert(token && !ingress.detached && ingress.progressed);
    mlan_buffer *p=card.rx_buf_list[(ingress.progressed-1)%RingSize];
    assert(p && p->buf_pa==token);
    assert(memory==p->pbuf+p->data_offset);
#ifdef ORCHARD_STATION_RING
    if (!station_test_receive(memory,token,n,dir)) return MLAN_STATUS_FAILURE;
#else
    assert(token<=RingSize+1 && p==&ingress.buffers[token-1]);
#endif
    ingress.detached=p;
    return MLAN_STATUS_SUCCESS;
}

static t_u8 *rx_device_bytes(mlan_buffer *p)
{
#ifdef ORCHARD_STATION_RING
    const unsigned index=ingress.progressed%RingSize;
    assert(ingress.descriptors[index].paddr==p->buf_pa);
    __builtin_memset(p->pbuf+p->data_offset,0xcc,RxBytes);
    return station_test_device(p->buf_pa,RxBytes);
#else
    return p->pbuf+p->data_offset;
#endif
}

static mlan_status rx_read(void *ctx,t_u32 reg,t_u32 *value)
{
    assert(ctx==&adapter && reg==card.reg->reg_rxbd_rdptr);
    *value=ring_position(ingress.progressed);
    return MLAN_STATUS_SUCCESS;
}

static mlan_status rx_write(void *ctx,t_u32 reg,t_u32 value)
{
    assert(ctx==&adapter && reg==card.reg->reg_rxbd_wrptr && locked);
    assert(value==ring_position(ingress.progressed+RingSize));
    ++ingress.write_count;
    return MLAN_STATUS_SUCCESS;
}

static t_s32 rx_compare(void *ctx,const void *x,const void *y,t_u32 n)
{
    assert(ctx==&adapter);
    return __builtin_memcmp(x,y,n);
}

static void rx_histogram(void *ctx,t_u32 index,t_u16 rate,t_s8 snr,t_s8 floor,t_u8 antenna)
{
    (void)rate; (void)snr; (void)floor; (void)antenna;
    assert(ctx==&adapter && !index && ingress.normal);
}

#ifndef ORCHARD_STATION_TIMEBASE
static mlan_status rx_time(void *ctx,t_u64 *ns)
{
    assert(ctx==&adapter && !locked && !ingress.normal && ingress.checks<3);
    *ns=ingress.clock[ingress.checks++];
    return ingress.checks==ingress.clock_fault ? MLAN_STATUS_FAILURE : MLAN_STATUS_SUCCESS;
}

static mlan_status rx_deliver(void *ctx,mlan_buffer *p)
{
    assert(ctx==&adapter && p==ingress.detached && !locked);
    ++ingress.received;
    const unsigned bytes=orchard_rx_copy(&adapter,p,Storage,ingress.link,ingress.output,ingress.limit);
    if (ingress.normal) {
        assert(!bytes && !p->bss_index && !p->orchard_rx_seen && !p->orchard_rx_revision);
        return MLAN_STATUS_SUCCESS;
    }
    if (!bytes) return MLAN_STATUS_FAILURE;
    ++ingress.accepted;
    assert(bytes==p->data_len-16 && !__builtin_memcmp(ingress.output,p->pbuf+p->data_offset,12));
    assert(ingress.output[12]==0x86 && ingress.output[13]==0xdd);
    assert(!__builtin_memcmp(ingress.output+14,p->pbuf+p->data_offset+30,bytes-14));
    return MLAN_STATUS_SUCCESS;
}
#else
static mlan_status rx_deliver(void *ctx,mlan_buffer *p)
{
    assert(ctx==&adapter && p==ingress.detached && !locked && !p->bss_index);
    assert(p->data_len==70 && !__builtin_memcmp(ingress.output,p->pbuf+p->data_offset,70));
    ++ingress.received;
    return MLAN_STATUS_SUCCESS;
}
#endif

static mlan_status rx_release(mlan_adapter *a,mlan_buffer *p,mlan_status rc)
{
    assert(a==&adapter && p==ingress.detached && !ingress.spare && !locked);
    ingress.spare=p;
    ingress.detached=NULL;
    ++ingress.released;
    __builtin_memset(p->pbuf,0xdd,Storage);
    return rc;
}

#ifndef ORCHARD_STATION_TIMEBASE
// Only on the bound peer worker. Never route a management frame to
// Ethernet or report it as an accepted peer data packet.
static mlan_status rx_observe(void *ctx,mlan_buffer *p)
{
    assert(ctx==&adapter && p==ingress.detached && !locked && p->bss_index==1);
    const RxPD *pd=orchard_ring_descriptor(&adapter,p);
    if (pd && pd->rx_pkt_type==PKT_TYPE_MGMT_FRAME) {
        assert(!p->orchard_rx_seen && !p->orchard_rx_revision);
        if (orchard_aw_take(&ingress.pending,&adapter,p,Storage,ingress.link)) {
            ++ingress.sampled;
            assert(!orchard_aw_take(&ingress.pending,&adapter,p,Storage,ingress.link));
        }
    }
    return wlan_ops_sta_process_rx_packet(ctx,p);
}
#endif

static void ingress_setup(void)
{
    adapter.rx_buf_size=RxBytes;
    adapter.pmlan_pcie_lock=&locked;
    adapter.prx_proc_lock=&locked;
    card.txrx_bd_size=RingSize;
    card.rxbd_rdptr=0;
    card.rxbd_wrptr=ring_position(RingSize);
    card.txbd_wrptr=0;
    mlan_callbacks *cb=&adapter.callbacks;
#ifdef ORCHARD_STATION_TIMEBASE
    cb->moal_get_boot_ktime=continuous;
#else
    cb->moal_get_boot_ktime=rx_time;
#endif
    cb->moal_memcmp=rx_compare;
    cb->moal_map_memory=rx_map;
#ifdef ORCHARD_STATION_RING
    cb->orchard_receive=rx_complete;
#else
    cb->moal_unmap_memory=rx_complete;
#endif
    cb->moal_read_reg=rx_read;
    cb->moal_write_reg=rx_write;
    cb->moal_alloc_mlan_buffer=rx_allocate;
    cb->moal_recv_packet=rx_deliver;
    cb->moal_hist_data_add=rx_histogram;
    adapter.ops.data_complete=rx_release;
    adapter.priv[0]->ops.process_rx_packet=wlan_ops_sta_process_rx_packet;
#ifndef ORCHARD_STATION_TIMEBASE
    adapter.priv[1]->rx_pkt_info=1;
    adapter.priv[1]->ops.process_rx_packet=rx_observe;
#endif
    util_init_list_head(&adapter,&adapter.rx_data_queue,MFALSE,NULL);
    adapter.rx_data_queue.plock=&locked;
    for (unsigned i=0;i<RingSize;++i) {
        card.rxbd_ring[i]=&ingress.descriptors[i];
        ingress.spare=&ingress.buffers[i];
        mlan_buffer *p=NULL;
        assert(wlan_pcie_reattach_pmbuf(&adapter,i,&p)==MLAN_STATUS_SUCCESS);
        assert(!ingress.spare && p==card.rx_buf_list[i]);
    }
    ingress.spare=&ingress.buffers[RingSize];
}

static mlan_buffer *queue_buffer(mlan_buffer *p)
{
    const unsigned index=ingress.progressed%RingSize;
#ifndef ORCHARD_STATION_TIMEBASE
    p->orchard_rx_revision=~(t_u64)0; /* recycled private metadata */
    p->orchard_rx_seen=~(t_u64)0;
#endif
    ++ingress.progressed;
#ifdef ORCHARD_STATION_RING
    const unsigned previous=ingress.progressed-1;
    /* Repeat the same failures for data frames and management actions. */
    const unsigned fault=previous>=4113 ? previous-4113 : previous;
    if (fault<3) {
        const mlan_pcie_data_buf descriptor=ingress.descriptors[index];
        station_test_refuse_rx(fault);
        assert(wlan_pcie_process_recv_data(&adapter)==MLAN_STATUS_FAILURE);
        assert(!locked && !ingress.detached && !adapter.rx_pkts_queued);
        assert(card.rx_buf_list[index]==p && card.rxbd_rdptr==ring_position(previous));
        assert(card.rxbd_wrptr==ring_position(previous+RingSize) && ingress.write_count==previous);
        assert(!__builtin_memcmp(&descriptor,&ingress.descriptors[index],sizeof(descriptor)));
    }
#endif
    assert(wlan_pcie_process_recv_data(&adapter)==MLAN_STATUS_SUCCESS);
    assert(!locked && ingress.detached==p && card.rx_buf_list[index]!=p);
    assert(card.rxbd_rdptr==ring_position(ingress.progressed));
    assert(adapter.rx_pkts_queued==1 && ingress.write_count==ingress.progressed);
    return p;
}

#ifndef ORCHARD_STATION_TIMEBASE
static mlan_buffer *fill_arrival(unsigned payload)
{
    const mlan_adapter *a=&adapter;
    const unsigned descriptor=Rx_PD_SIZEOF(a);
    const unsigned index=ingress.progressed%RingSize;
    mlan_buffer *p=card.rx_buf_list[index];
    assert(p && p->buf_pa && !adapter.rx_pkts_queued && payload<=OrchardInPayloadMax);
    t_u8 *header=rx_device_bytes(p);
    __builtin_memset(header,0,RxBytes);
    const unsigned frame_len=70+payload;
    store16(header,PCIE_INTF_HEADER_LEN+descriptor+frame_len);
    store16(header+2,MLAN_TYPE_DATA);
    RxPD *pd=(RxPD *)(header+PCIE_INTF_HEADER_LEN);
    pd->bss_type=ingress.normal ? MLAN_BSS_TYPE_STA : MLAN_BSS_TYPE_WIFIDIRECT;
    pd->rx_pkt_length=frame_len;
    pd->rx_pkt_offset=descriptor;
    pd->rx_info=(44<<5)|BAND_5GHZ;
    t_u8 *frame=(t_u8 *)pd+pd->rx_pkt_offset;
    __builtin_memcpy(frame,ingress.normal ? station.curr_addr : ingress.link->local,6);
    __builtin_memcpy(frame+6,ingress.link->remote,6);
    frame[12]=(frame_len-14)>>8;
    frame[13]=(t_u8)(frame_len-14);
    __builtin_memcpy(frame+14,orchard_peer_snap,10);
    store16(frame+24,(t_u16)ingress.progressed);
    frame[28]=0x86; frame[29]=0xdd;
    t_u8 *ip=frame+30;
    ip[0]=0x60;
    ip[4]=payload>>8; ip[5]=(t_u8)payload;
    ip[6]=59; ip[7]=255;
    ip[8]=ip[24]=0xfe; ip[9]=ip[25]=0x80;
    ip[23]=2; ip[39]=3;
    __builtin_memset(ip+40,0x5a,payload);
    return p;
}

static mlan_buffer *ring_arrival(unsigned payload)
{
    return queue_buffer(fill_arrival(payload));
}

static void action_cases(const t_u8 fields[77])
{
    const orchard_peer_binding *link=ingress.link;
    const unsigned start=ingress.released, delivered=ingress.received;
    const unsigned checked=ingress.checks;
    const t_u64 tsf=now/1000, device=(tsf+7654321)*1000;
    const orchard_rx_latch first={*link,device-10000000,tsf-10001,tsf-9999,0,0};
    unsigned confirmed=0;
    assert(!ingress.sampled && !ingress.pending.stamp.early_ns);
    for (unsigned i=0;i<80;++i) {
        const unsigned fault=i<64 ? 0 : i-63;
        mlan_buffer *p=card.rx_buf_list[ingress.progressed%RingSize];
        t_u8 *hdr=rx_device_bytes(p);
        __builtin_memset(hdr,0,RxBytes);
        t_u8 *raw=hdr+PCIE_INTF_HEADER_LEN;
        unsigned bytes=action_frame(raw,RxBytes-PCIE_INTF_HEADER_LEN,link,fields,device,i&1);
        store16(hdr,bytes+PCIE_INTF_HEADER_LEN);
        store16(hdr+2,MLAN_TYPE_DATA);
        if (fault==1) raw[bytes-77-16]^=1;
        if (fault==2) raw[bytes-77]=0;
        if (fault==3) --((RxPD *)raw)->rx_pkt_length;
        const unsigned samples=ingress.sampled;
        queue_buffer(p);
        if (fault==4) ++p->orchard_association;
        if (fault==5) ++p->orchard_rx[1];
        if (fault==6) adapter.scan_processing=MTRUE;
        t_u8 count=1;
        adapter.rx_lock_flag=MTRUE;
        assert(mlan_rx_process(&adapter,&count)==MLAN_STATUS_SUCCESS && !count && !ingress.spare);
        count=1;
        adapter.rx_lock_flag=MFALSE;
        assert(mlan_rx_process(&adapter,&count)==MLAN_STATUS_SUCCESS && count==1);
        adapter.scan_processing=MFALSE;
        assert(ingress.spare==p && !ingress.detached && ingress.released==start+i+1);
        assert(!adapter.rx_pkts_queued && ingress.received==delivered && ingress.checks==checked);
        for (unsigned j=0;j<Storage;++j) assert(p->pbuf[j]==0xdd);
        assert(ingress.sampled==samples+(!fault || fault>6));
        orchard_rx_latch second={*link,device+100000,tsf+99,tsf+101,0,0};
        orchard_aw_observation result={.late=17};
        orchard_peer_binding bound=*link;
        if (fault==7) ++bound.remote[5];
        if (fault==8) ++bound.association;
        if (fault==9) ++second.binding.epoch[0];
        if (fault==10) ++station.curr_bss_params.bss_descriptor.mac_address[3];
        if (fault==11) ++station.curr_addr[4];
        if (fault==12) ++adapter.country_code[0];
        if (fault==13) adapter.radio_on=MFALSE;
        if (fault==14) station.curr_bss_params.bss_descriptor.channel=6;
        if (fault==15) second.first_us=0;
        if (fault==16) adapter.enable_net_mon=1;
        int ok=orchard_aw_confirm(&result,&ingress.pending,&adapter,&bound,&first,&second,100);
        assert(ok==!fault && !ingress.pending.stamp.early_ns);
        if (ok) {
            assert(result.early<tsf && result.late>tsf && result.confirmed==tsf+101);
            assert(result.timing.counter==3 && orchard_aw_same_peer(&result.binding,link));
            ++confirmed;
        } else assert(result.late==17 && !result.early);
        if (fault==10) --station.curr_bss_params.bss_descriptor.mac_address[3];
        if (fault==11) --station.curr_addr[4];
        if (fault==12) --adapter.country_code[0];
        adapter.radio_on=MTRUE;
        station.curr_bss_params.bss_descriptor.channel=link->channel;
        adapter.enable_net_mon=0;
        assert(!orchard_aw_confirm(&result,&ingress.pending,&adapter,link,&first,&second,100));
    }
    assert(confirmed==64 && ingress.sampled==74);
    puts("Passed: 64 action timestamps after buffer release, 16 failures, no data delivery or slot reuse.");
}

static void ingress_cases(const orchard_aw_grant *remote,orchard_local_aw owner,const t_u8 *request,
                          const t_u8 fields[77])
{
    ingress_setup();
    ingress.link=&remote->peer;
    owner.revision=1;
    owner.policy=sync_setup(&adapter,remote,request);
    assert(orchard_aw_replace(&adapter,remote,&owner));
    for (unsigned i=0;i<4096+17;++i) {
        unsigned bad=i<4096 ? 0 : i-4095;
        const unsigned length=bad ? 45 : i%(OrchardInPayloadMax+1);
        const unsigned bytes=length+54;
        ingress.normal=!bad && (i%4==3);
        ingress.checks=0;
        ingress.clock_fault=bad<=3 ? bad : 0;
        ingress.limit=bytes-(bad==4);
        ingress.clock[0]=owner.open_ns;
        ingress.clock[1]=owner.open_ns+100;
        ingress.clock[2]=owner.close_ns-remote->slot.worst_ns;
        if (bad==5) --ingress.clock[0];
        if (bad==6) ingress.clock[1]=owner.open_ns-1;
        if (bad==7) ingress.clock[2]=ingress.clock[1]-1;
        if (bad==8) ++ingress.clock[2];
        __builtin_memset(ingress.output,0x39,sizeof(ingress.output));
        mlan_buffer *p=ring_arrival(length);
        const unsigned previous=ingress.accepted,callback=ingress.received;
        t_u8 count=1;
        if (bad || !(i%16)) {
            adapter.rx_lock_flag=MTRUE;
            assert(mlan_rx_process(&adapter,&count)==MLAN_STATUS_SUCCESS && count==0);
            assert(adapter.rx_pkts_queued==1 && !ingress.spare && ingress.detached==p);
            adapter.rx_lock_flag=MFALSE;
            count=1;
        }
        if (bad==9) ++p->orchard_rx_revision;
        if (bad==10) ++p->orchard_association;
        if (bad==11) adapter.scan_processing=MTRUE;
        if (bad==12) adapter.country_code[0]='Z';
        if (bad==13) {
            ++owner.revision;
            assert(orchard_aw_replace(&adapter,remote,&owner));
        }
        if (bad==14) {
            t_u8 off[12]={1};
            assert(orchard_aw_update(&adapter,0,OrchardSyncEnable,off,sizeof(off)));
        }
        if (bad==15) assert(orchard_aw_update(&adapter,&remote->peer,OrchardSyncSequence,request,400));
        if (bad==16) ++adapter.orchard_aw.control.master[5];
        if (bad==17) orchard_aw_revoke(&adapter.orchard_aw);
        assert(mlan_rx_process(&adapter,&count)==MLAN_STATUS_SUCCESS && count==1);
        assert(!adapter.rx_pkts_queued && !adapter.mlan_rx_processing && !adapter.more_rx_task_flag);
        // An obsolete AP association is rejected at the RxPD, before MOAL.
        assert(ingress.received==callback+(bad!=10));
        assert(!locked && !ingress.detached && ingress.spare==p && ingress.released==i+1);
        const int valid=!bad && !ingress.normal;
        assert(ingress.accepted==previous+valid);
        if (valid) {
            assert(ingress.checks==3 && ingress.output[14]==0x60 && ingress.output[53]==3);
            for (unsigned j=54;j<bytes;++j) assert(ingress.output[j]==0x5a);
        } else {
            const unsigned empty=(bad==3 || bad==7 || bad==8) ? 0 : 0x39;
            for (unsigned j=0;j<bytes;++j) assert(ingress.output[j]==empty);
        }
        for (unsigned j=bytes;j<sizeof(ingress.output);++j) assert(ingress.output[j]==0x39);
        adapter.scan_processing=MFALSE;
        adapter.country_code[0]='U';
        if (bad>=14 && bad<17) {
            owner.policy=sync_setup(&adapter,remote,request);
            ++owner.revision;
            assert(orchard_aw_replace(&adapter,remote,&owner));
        }
    }
    assert(ingress.accepted==3072 && ingress.received==4112 && ingress.released==4113);
    action_cases(fields);
#ifdef ORCHARD_STATION_RING
    assert(ingress.progressed==4193);
    for (unsigned i=0;i<RingSize;++i) {
        const mlan_buffer *p=card.rx_buf_list[i];
        assert(station_test_unmap(p->pbuf+p->data_offset,p->buf_pa,RxBytes,PCI_DMA_FROMDEVICE));
        card.rx_buf_list[i]=NULL;
    }
    station_test_drained(0,ingress.progressed,RingSize);
#endif
    adapter.callbacks.moal_get_boot_ktime=continuous;
    puts("Passed: PCIe RX 3072 peer and 1024 station frames, 17 timing, lifetime and policy failures.");
}
#endif
