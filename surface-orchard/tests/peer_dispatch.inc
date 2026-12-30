// SPDX-License-Identifier: GPL-2.0-only
// Run the registered output through MLAN, including the real WMM decision
// and the 8897 ring. Only the device and mapping backend are synthetic.
static struct {
    mlan_pcie_data_buf ring[RingSize];
    t_u8 ethernet[OrchardOutMax];
    unsigned count,posted,finished,failed,maps,unmaps;
    t_u16 sequence;
    t_u32 consumer;
    t_u64 address;
} peer_tx;

#ifdef ORCHARD_PEER_BURST
enum { BurstTurns=10*RingSize };
#ifdef ORCHARD_TX_RECEIPT
#ifdef ORCHARD_TX_DRAIN
#ifdef ORCHARD_PEER_RX_INFO
#ifdef ORCHARD_TX_OVERLAP
enum { OrderTurns=30*RingSize };
#else
enum { OrderTurns=24*RingSize };
#endif
#else
enum { OrderTurns=20*RingSize };
#endif
static unsigned drain_reads;
static int drain_fault;
#else
enum { OrderTurns=18*RingSize };
#endif
#else
enum { OrderTurns=6*RingSize };
#endif
#else
enum { BurstTurns=0, OrderTurns=0 };
#endif
#ifdef ORCHARD_PEER_PASS
enum { DispatchTurns=4*RingSize };
enum { EchoTurns=2*RingSize };
static void check_duplex(orchard_probe *,const orchard_aw_grant *);
extern int peer_handoff_more(t_u64,const t_u8 *,unsigned);
#else
enum { DispatchTurns=2*RingSize };
enum { EchoTurns=0 };
#endif

enum dispatch_fault {
    Send, Busy, StationTX, StationPriority, OtherEvent, OtherCommand, Credit, RingFlush,
    PacketTrace, ClosedRole, JoinedRole, DriverDown, MissingSlot, NoCallback, Copied,
    RxPending, RegistrationGone, OldToken, OtherChannel, OldClock, Ended, NewPolicy,
    TxPause, ScanStarts, PacketMoved, GrantShortened, RefuseDoorbell, DispatchEnd
};
static enum dispatch_fault tx_fault;
static mlan_status dispatch_done(t_void *,mlan_buffer *,mlan_status);

// Reverse each interruption at unmap, not before the last admission check.
static void dispatch_interrupt(int restore)
{
    static t_u64 before;
    mlan_private *peer=adapter.priv[1];
    orchard_probe *p=adapter.orchard_probe_slot;
    orchard_tx_packet *packet=(orchard_tx_packet *)output_storage;
    switch (tx_fault) {
    case Busy: adapter.data_sent^=1; break;
    case StationTX: station.wmm.tx_pkts_queued.value^=1; break;
    case StationPriority: adapter.bypass_pkt_count.value^=1; break;
    case OtherEvent: adapter.event_received^=1; break;
    case OtherCommand: adapter.cmd_sent^=1; break;
    case Credit: card.txbd_pending^=1; break;
    case RingFlush: card.txbd_flush^=1; break;
    case PacketTrace: adapter.tp_state_on^=1; break;
    case ClosedRole: peer->port_open^=1; break;
    case JoinedRole: peer->media_connected^=1; break;
    case DriverDown: adapter.driver_status^=1; break;
    case MissingSlot: card.txbd_ring[0]=card.txbd_ring[0] ? NULL : &peer_tx.ring[0]; break;
    case NoCallback:
        adapter.callbacks.moal_send_packet_complete=adapter.callbacks.moal_send_packet_complete ?
            NULL : dispatch_done;
        break;
    case Copied: adapter.init_para.copy_on_tx^=1; break;
    case RxPending: adapter.orchard_rx_due^=1; break;
    case RegistrationGone: p->box.cancelled^=1; break;
    case OldToken: p->token^=1; break;
    case OtherChannel: station.curr_bss_params.bss_descriptor.channel^=1; break;
    case OldClock: case Ended:
        if (restore) now=before;
        else {
            before=now;
            now=tx_fault==OldClock ? packet->handed_ns-1 : packet->home.end_ns;
        }
        break;
    case NewPolicy: adapter.orchard_aw.policy^=1; break;
    case TxPause: peer->tx_pause^=1; break;
    case ScanStarts: adapter.scan_processing^=1; break;
    case PacketMoved: packet->origin^=1; break;
    case GrantShortened:
        if (restore) packet->until_ns=before;
        else { before=packet->until_ns; packet->until_ns=now-1; }
        break;
    default: break;
    }
}

static mlan_status dispatch_done(t_void *ctx,mlan_buffer *packet,mlan_status status)
{
    t_u32 port=0;
    assert(ctx==&adapter && !locked && output_live && !peer_tx.address);
    assert((t_u8 *)packet==output_storage && packet->bss_index==1);
    assert(orchard_tx_finish(ctx,packet,status,&port)==status && port==1);
    assert(!orchard_tx_owned(ctx,packet));
    ++peer_tx.finished;
    if (status!=MLAN_STATUS_SUCCESS) ++peer_tx.failed;
    return output_free(ctx,(t_u8 *)packet);
}

static mlan_status dispatch_map(t_void *ctx,t_u8 *bytes,t_u64 *token,t_u32 len,t_u32 dir)
{
    assert(ctx==&adapter && adapter.mlan_processing && !locked && !peer_tx.address);
    assert(dir==PCI_DMA_TODEVICE && len==load16(bytes) && load16(bytes+2)==MLAN_TYPE_DATA);
    *token=station_test_map(bytes,len,dir);
    if (!*token) return MLAN_STATUS_FAILURE;
    peer_tx.address=*token;
    ++peer_tx.maps;
    dispatch_interrupt(0);
    return MLAN_STATUS_SUCCESS;
}

static mlan_status dispatch_unmap(t_void *ctx,t_u8 *bytes,t_u64 token,t_u32 len,t_u32 dir)
{
    assert(ctx==&adapter && token && token==peer_tx.address && dir==PCI_DMA_TODEVICE);
    assert(station_test_unmap(bytes,token,len,dir));
    dispatch_interrupt(1);
    peer_tx.address=0;
    ++peer_tx.unmaps;
    return MLAN_STATUS_SUCCESS;
}

static mlan_status dispatch_read(t_void *ctx,t_u32 reg,t_u32 *value)
{
#ifdef ORCHARD_TX_DRAIN
    if (!reg) {
        assert(ctx==&adapter && locked && peer_tx.address && card.txbd_pending==1);
        assert(peer_tx.posted==drain_reads+1 && card.txbd_wrptr==ring_position(peer_tx.posted));
        ++drain_reads;
        *value=drain_fault==1 ? 0xffffffffU : 0;
        return drain_fault==2 ? MLAN_STATUS_FAILURE : MLAN_STATUS_SUCCESS;
    }
#endif
    assert(ctx==&adapter && reg==card.reg->reg_txbd_rdptr);
    *value=(peer_tx.consumer<<TXBD_RW_PTR_START)|card.rxbd_rdptr;
    return MLAN_STATUS_SUCCESS;
}

static mlan_status dispatch_write(t_void *ctx,t_u32 reg,t_u32 value)
{
    assert(ctx==&adapter && adapter.mlan_processing && locked && reg==card.reg->reg_txbd_wrptr);
    assert((value&0xffff)==card.rxbd_wrptr && value>>TXBD_RW_PTR_START==ring_position(peer_tx.posted+1));
    const unsigned index=peer_tx.posted%RingSize;
    const mlan_pcie_data_buf *d=&peer_tx.ring[index];
    const mlan_buffer *p=card.tx_buf_list[index];
    assert((const t_u8 *)p==output_storage && p->bss_index==1 && p->buf_pa==peer_tx.address);
    assert(d->paddr==p->buf_pa && d->len==p->data_len && d->len==d->frag_len);
    assert(!d->offset && d->flags==(MLAN_BD_FLAG_SOP|MLAN_BD_FLAG_EOP));
    const t_u8 *bytes=station_test_device(d->paddr,d->len);
    const TxPD *pd=(const TxPD *)(bytes+PCIE_INTF_HEADER_LEN);
    assert(pd->bss_type==MLAN_BSS_TYPE_WIFIDIRECT && !pd->bss_num && !pd->tx_pkt_type);
    assert(pd->tx_pkt_length==peer_tx.count+16 &&
           PCIE_INTF_HEADER_LEN+pd->tx_pkt_offset+pd->tx_pkt_length==d->len);
    const t_u8 *frame=(const t_u8 *)pd+pd->tx_pkt_offset;
    const t_u8 snap[]={170,170,3,0,23,242,8,0,3,4};
    assert(!__builtin_memcmp(frame,peer_tx.ethernet,12));
    assert(frame[12]*256u+frame[13]==peer_tx.count+2 && !__builtin_memcmp(frame+14,snap,10));
    assert(load16(frame+24)==peer_tx.sequence && !load16(frame+26));
    assert(!__builtin_memcmp(frame+28,peer_tx.ethernet+12,peer_tx.count-12));
    if (tx_fault==RefuseDoorbell) return MLAN_STATUS_FAILURE;
#ifdef ORCHARD_TX_DRAIN
    assert(peer_tx.posted==drain_reads);
#endif
    ++peer_tx.posted;
    return MLAN_STATUS_SUCCESS;
}

static void dispatch_submit(orchard_probe *p,const orchard_aw_grant *g,unsigned mode)
{
    t_u8 *eth=peer_tx.ethernet;
    const unsigned n=peer_tx.count=(mode&1) ? OrchardOutMax : OrchardOutMin;
    peer_tx.sequence=p->out_sequence;
    __builtin_memset(eth,0,n);
    __builtin_memcpy(eth,g->peer.remote,6);
    __builtin_memcpy(eth+6,g->peer.local,6);
    eth[12]=0x86; eth[13]=0xdd; eth[14]=0x60;
    eth[18]=(n-54)>>8; eth[19]=(t_u8)(n-54); eth[20]=59; eth[21]=255;
    eth[22]=eth[38]=0xfe; eth[23]=eth[39]=0x80; eth[37]=1; eth[53]=2;
    if (mode&2) {
        const t_u8 group[]={0x33,0x33,0,0,0,0xfb};
        __builtin_memcpy(eth,group,6);
        eth[38]=0xff; eth[39]=2; eth[53]=0xfb;
    }
    for (unsigned i=54;i<n;++i) eth[i]=(t_u8)(mode+i);
    assert(!output_live && !adapter.mlan_processing && !locked);
    peer_handoff_output(now,eth,n);
    assert(p->outbox.state==OrchardOutReady);
}

static void dispatch_interrupted(orchard_probe *p,const orchard_aw_grant *g,unsigned mode)
{
    dispatch_submit(p,g,mode);
#ifdef ORCHARD_PEER_BURST
    peer_tx.ethernet[17]^=1;
    assert(peer_handoff_more(now,peer_tx.ethernet,peer_tx.count));
    peer_tx.ethernet[17]^=1;
    assert(p->outbox.next.count==peer_tx.count);
#endif
}

static void check_interruptions(orchard_probe *p,const orchard_aw_grant *g)
{
    for (tx_fault=Busy;tx_fault<DispatchEnd;++tx_fault) {
        const unsigned released=output_released,done=peer_tx.finished,maps=peer_tx.maps;
        if (tx_fault<=Copied) {
            // A busy station never has to compete with an outbound peer.
            dispatch_interrupted(p,g,tx_fault);
            adapter.mlan_processing=MTRUE;
            dispatch_interrupt(0);
            orchard_worker_egress(&adapter);
            dispatch_interrupt(1);
            adapter.mlan_processing=MFALSE;
            assert(peer_tx.maps==maps && peer_tx.finished==done && !adapter.bypass_pkt_count.value);
            assert(output_released==released+(tx_fault!=ClosedRole && tx_fault!=JoinedRole));
        }
        // Also change the station just after successful DMA synchronization.
        if (tx_fault!=MissingSlot && tx_fault!=NoCallback) {
            dispatch_interrupted(p,g,tx_fault);
            assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS);
            assert(peer_tx.maps==maps+1 && peer_tx.unmaps==peer_tx.maps);
            assert(peer_tx.finished==done+1 && peer_tx.failed==peer_tx.finished);
            if (tx_fault==RefuseDoorbell) {
                assert(!card.txbd_wrptr && !adapter.data_sent && !card.last_tx_pkt_size[0]);
                assert(!peer_tx.ring[0].len && !peer_tx.ring[0].frag_len && !peer_tx.ring[0].flags);
            }
        }
        assert(!adapter.data_sent && !adapter.mlan_processing && !locked && !output_live);
        assert(!card.txbd_wrptr && !card.txbd_rdptr && !card.txbd_pending && !peer_tx.posted);
        assert(!card.tx_buf_list[0] && !peer_tx.ring[0].paddr && !peer_tx.address);
        assert(!adapter.bypass_pkt_count.value && !station.wmm.tx_pkts_queued.value);
        assert(p->outbox.state==OrchardOutEmpty && p->publication.state==OrchardReplyReady);
#ifdef ORCHARD_PEER_BURST
        assert(!p->outbox.next.count && !p->outbox.posting && !p->outbox.mapped);
#endif
    }
    tx_fault=Send;
    for (unsigned fault=0;fault<4;++fault) {
        const unsigned done=peer_tx.finished,maps=peer_tx.maps;
        // The overflow fixture uses 0xffffff00, valid for short frames.
        dispatch_interrupted(p,g,fault|1);
        station_test_refuse_tx(fault);
        assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS);
        assert(p->outbox.state==OrchardOutEmpty);
        assert(!output_live && !card.txbd_wrptr && !peer_tx.address && peer_tx.maps==maps);
        assert(peer_tx.finished==done+1 && peer_tx.failed==peer_tx.finished && !peer_tx.posted);
    }
}

#include "PeerGroupWorker.h"
#include "peer_groups.inc"

static void prepare_dispatch_queues(void)
{
    util_scalar_init(&adapter,&adapter.bypass_pkt_count,0,&locked,NULL);
    for (unsigned i=0;i<2;++i) {
        mlan_private *port=adapter.priv[i];
        util_init_list_head(&adapter,&port->bypass_txq,MFALSE,NULL);
        port->bypass_txq.plock=&locked;
        util_scalar_init(&adapter,&port->wmm.tx_pkts_queued,0,&locked,NULL);
    }
    for (unsigned i=0;i<RingSize;++i) card.txbd_ring[i]=&peer_tx.ring[i];
}

#ifdef ORCHARD_PEER_TX_YIELD
// Hold the preceding ring position for exactly one pass, including rollover.
// No allocation, descriptor write, extra wake or sequence number is allowed.
static void dispatch_hold(orchard_probe *p,unsigned position,int blocked,int whole_pass)
{
    const unsigned index=(position+RingSize-1)%RingSize;
    const unsigned before=output_released,maps=peer_tx.maps;
    const t_u16 sequence=p->out_sequence;
    mlan_buffer occupied={0};
    assert(card.txbd_wrptr==ring_position(position) && card.txbd_rdptr==card.txbd_wrptr);
    assert(!card.txbd_pending && !card.tx_buf_list[index] && !output_live && !locked);
    card.txbd_pending=1;
    card.tx_buf_list[index]=&occupied;
    card.txbd_rdptr=ring_position(position+2*RingSize-1);
    if (whole_pass) {
        const t_u64 serial=p->publication.serial;
        predict_main();
        assert(p->publication.state==OrchardReplyReady && p->publication.serial==serial+1);
    } else {
        adapter.mlan_processing=MTRUE;
        orchard_worker_egress(&adapter);
    }
    assert(p->outbox.state==OrchardOutReady && p->outbox.frame.after_tx==card.txbd_wrptr+1);
    assert(p->outbox.frame.count==peer_tx.count &&
           !__builtin_memcmp(p->outbox.frame.bytes,peer_tx.ethernet,peer_tx.count));
    if (blocked) {
        orchard_worker_egress(&adapter);
        assert(p->outbox.state==OrchardOutEmpty);
    }
    assert(!output_live && !locked && before==output_released && peer_tx.maps==maps &&
           sequence==p->out_sequence && card.tx_buf_list[index]==&occupied && card.txbd_pending==1);
    adapter.mlan_processing=MFALSE;
    card.txbd_rdptr=card.txbd_wrptr;
    card.tx_buf_list[index]=NULL;
    card.txbd_pending=0;
}

static void dispatch_drop_stale(orchard_probe *p,const orchard_aw_grant *g)
{
    const unsigned maps=peer_tx.maps,posted=peer_tx.posted;
    for (unsigned n=0;n<7;++n) {
        dispatch_submit(p,g,n);
        dispatch_hold(p,0,n==0,0);
        adapter.mlan_processing=MTRUE;
        switch (n) {
        case 1: p->token^=1; break;
        case 2: adapter.orchard_aw.policy^=1; break;
        case 3: p->outbox.frame.until_ns=now-1; break;
        case 4: card.txbd_rdptr=card.txbd_wrptr=ring_position(1); break;
        case 5: p->outbox.frame.last_ns=now+1; break;
        case 6: card.txbd_flush=1; break;
        }
        orchard_worker_egress(&adapter);
        adapter.mlan_processing=MFALSE;
        if (n==1) p->token^=1;
        if (n==2) adapter.orchard_aw.policy^=1;
        if (n==4) card.txbd_rdptr=card.txbd_wrptr=0;
        if (n==6) card.txbd_flush=0;
        assert(p->outbox.state==OrchardOutEmpty && peer_tx.maps==maps && peer_tx.posted==posted);
        const t_u8 *bytes=(const t_u8 *)&p->outbox.frame;
        for (unsigned j=0;j<sizeof(p->outbox.frame);++j) assert(!bytes[j]);
        assert(!output_live && !locked && !adapter.bypass_pkt_count.value);
    }
}

#ifdef ORCHARD_PEER_PASS
static void dispatch_reject_follow(orchard_probe *p,const orchard_aw_grant *g)
{
    const unsigned maps=peer_tx.maps,posted=peer_tx.posted;
    const t_u16 sequence=p->out_sequence;
    for (unsigned n=0;n<22;++n) {
        dispatch_submit(p,g,n);
        dispatch_hold(p,0,0,0);
        adapter.mlan_processing=MTRUE;
        orchard_peer_frame_copy *f=&p->outbox.frame;
        orchard_publication *pub=&p->publication;
        const t_u64 first=pub->serial;
        switch (n) {
        case 0: ++f->start_ns; break;
        case 1: --f->end_ns; break;
        case 2: ++f->budget_ns; break;
        case 3: f->remote[3]^=1; break;
        case 4: f->master[4]^=1; break;
        case 5: f->followed=1; break;
        case 6: ++f->registration.association; break;
        case 7: ++f->registration.sampled_ns; break;
        case 8: --f->observed_ns; break;
        case 9: f->last_ns=f->until_ns+1; break;
        case 10: ++f->until_ns; break;
        case 11: ++f->policy; break;
        case 12: ++f->revision; break;
        case 13: --f->serial; break;
        case 14: f->after_tx=0; break;
        case 15:
            orchard_aw_withdraw(&adapter.orchard_aw);
            orchard_worker_publish(&adapter);
            assert(pub->state==OrchardReplyReady && pub->serial==first+1 &&
                   f->followed && f->serial==pub->serial);
            break;
        default:
            pub->bytes[orchard_reply_offset((enum orchard_sync_key)(1u<<(n-16)))]^=1;
            break;
        }
        orchard_aw_withdraw(&adapter.orchard_aw);
        orchard_worker_publish(&adapter);
        assert(pub->state==OrchardReplyReady && pub->serial==first+1+(n==15) && f->serial!=pub->serial);
        orchard_worker_egress(&adapter);
        adapter.mlan_processing=MFALSE;
        assert(p->outbox.state==OrchardOutEmpty && !output_live && !locked && !adapter.bypass_pkt_count.value);
        assert(peer_tx.maps==maps && peer_tx.posted==posted && sequence==p->out_sequence);
        const t_u8 *bytes=(const t_u8 *)f;
        for (unsigned j=0;j<sizeof(*f);++j) assert(!bytes[j]);
    }
}
#endif
#endif

#ifdef ORCHARD_PEER_BURST
#include "peer_burst.inc"
#endif

static void configure_dispatch(void)
{
    mlan_private *peer=adapter.priv[1];
    assert(!peer->media_connected && !peer->port_open && peer_tx.maps==peer_tx.unmaps && !card.txbd_pending);
    peer->ops.process_txpd=wlan_ops_sta_process_txpd;
    peer->intf_hr_len=PCIE_INTF_HEADER_LEN;
    output_fault=0;
    adapter.callbacks.moal_malloc=output_allocate;
    adapter.callbacks.moal_mfree=output_free;
    adapter.callbacks.moal_send_packet_complete=dispatch_done;
    adapter.callbacks.moal_map_memory=dispatch_map;
    adapter.callbacks.moal_unmap_memory=dispatch_unmap;
    adapter.callbacks.moal_read_reg=dispatch_read;
    adapter.callbacks.moal_write_reg=dispatch_write;
    prepare_dispatch_queues();
}

#ifdef ORCHARD_PEER_FOLLOW
static void follow_duplex(orchard_probe *p,const orchard_aw_grant *g)
{
    const mlan_callbacks saved=adapter.callbacks;
    mlan_private *peer=adapter.priv[1];
    const __typeof__(peer->ops) ops=peer->ops;
    const unsigned header=peer->intf_hr_len,info=peer->rx_pkt_info;
    const __typeof__(adapter.pmlan_rx_lock) prior=adapter.pmlan_rx_lock;
    configure_dispatch();
    check_duplex(p,g);
    for (unsigned i=0;i<RingSize;++i) {
        assert(!card.tx_buf_list[i] && !peer_tx.ring[i].paddr);
        card.txbd_ring[i]=NULL;
    }
    adapter.pmlan_rx_lock=prior;
    peer->ops=ops;
    peer->intf_hr_len=header;
    peer->rx_pkt_info=info;
    adapter.callbacks=saved;
    assert(station.media_connected && station.port_open && !peer->media_connected && !peer->port_open);
}
#endif

static void check_dispatch(orchard_probe *p,const orchard_aw_grant *g)
{
    const mlan_callbacks saved=adapter.callbacks;
    mlan_private *peer=adapter.priv[1];
    const __typeof__(peer->ops) ops=peer->ops;
    const unsigned header=peer->intf_hr_len;
    assert(!peer_tx.maps);
    configure_dispatch();

    // Negative control: PENDING does not mean the WMM classifier kept it.
    dispatch_submit(p,g,0);
    adapter.mlan_processing=MTRUE;
    orchard_tx_packet *wmm=orchard_worker_packet(&adapter);
    assert(wmm && mlan_send_packet(&adapter,&wmm->packet)==MLAN_STATUS_PENDING);
    adapter.mlan_processing=MFALSE;
    assert(!output_live && peer_tx.failed==1 && peer_tx.finished==1 && !peer_tx.maps);
    predict_main();

    check_interruptions(p,g);
#ifdef ORCHARD_PEER_TX_YIELD
    dispatch_drop_stale(p,g);
#endif
#ifdef ORCHARD_PEER_PASS
    dispatch_reject_follow(p,g);
#endif
    const unsigned failed=peer_tx.failed,prior=peer_tx.maps;
    for (unsigned i=0;i<DispatchTurns;++i) {
#if defined(ORCHARD_PEER_FULL_RX) && !defined(ORCHARD_PEER_PASS)
        // A complete MLAN pass withdraws and republishes the agreement.
        // Merely calling the egress routine twice skips that transition.
        dispatch_submit(p,g,i);
        dispatch_hold(p,i,0,1);
        assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS && !locked && !adapter.mlan_processing);
        assert(!output_live && p->outbox.state==OrchardOutEmpty && peer_tx.maps==prior+i && peer_tx.posted==i);
#endif
        dispatch_submit(p,g,i);
#if defined(ORCHARD_PEER_PASS) && !defined(ORCHARD_PEER_BURST)
        // A distinct frame arriving before the first worker turn.
        t_u8 next[OrchardOutMax];
        __builtin_memcpy(next,peer_tx.ethernet,peer_tx.count);
        next[17]^=1; // another IPv6 flow label
        assert(!peer_handoff_more(now,next,peer_tx.count));
#endif
#ifdef ORCHARD_PEER_TX_YIELD
        dispatch_hold(p,i,0,i>=2*RingSize);
#endif
        assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS);
        assert(!locked && !adapter.mlan_processing && output_live && p->outbox.state==OrchardOutEmpty);
        assert(peer_tx.posted==i+1 && peer_tx.maps==prior+i+1 && peer_tx.finished==i+failed);
        assert(card.txbd_pending==1 && card.txbd_wrptr==ring_position(i+1));
        assert(wlan_bypass_tx_list_empty(&adapter) && wlan_wmm_lists_empty(&adapter));
        assert(wlan_pcie_send_data_complete(&adapter)==MLAN_STATUS_SUCCESS && output_live);
        peer_tx.consumer=ring_position(i+1);
        assert(wlan_pcie_send_data_complete(&adapter)==MLAN_STATUS_SUCCESS);
        assert(!card.txbd_pending && card.txbd_rdptr==peer_tx.consumer && !adapter.data_sent);
        assert(!output_live && peer_tx.unmaps==prior+i+1 && peer_tx.failed==failed && peer_tx.finished==i+failed+1);
        assert(!peer->media_connected && !peer->port_open && station.media_connected && station.port_open);
    }
    assert(!card.txbd_wrptr && !card.txbd_rdptr && !locked);
#ifdef ORCHARD_PEER_PASS
    check_duplex(p,g);
#ifdef ORCHARD_PEER_BURST
    check_burst(p,g);
#else
    printf("Peer burst baseline: %u second frames dropped before egress. Host only.\n",DispatchTurns);
#endif
#endif
    check_groups(p);
    for (unsigned i=0;i<RingSize;++i) {
        assert(!card.tx_buf_list[i] && !peer_tx.ring[i].paddr);
        card.txbd_ring[i]=NULL;
    }
    peer->ops=ops;
    peer->intf_hr_len=header;
    adapter.callbacks=saved;
#ifdef ORCHARD_PEER_PASS
    printf("Peer whole pass: %u resumed, 22 refused, no stale publication reuse. Host only.\n",2*RingSize);
#elif defined(ORCHARD_PEER_FULL_RX)
    printf("Peer whole pass: %u held frames lost after republication. Host only.\n",2*RingSize);
#endif
#ifdef ORCHARD_PEER_TX_YIELD
    printf("Peer TX yield: %u resumed, 7 stale or blocked frames discarded. Host only.\n",DispatchTurns);
#endif
    printf("Peer dispatch: WMM drop reproduced, %u refusals, %u posted, %u wraps. No card.\n",
           failed-1+Copied,peer_tx.posted,peer_tx.posted/RingSize);
}
