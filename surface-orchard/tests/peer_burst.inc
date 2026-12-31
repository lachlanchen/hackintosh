// SPDX-License-Identifier: GPL-2.0-only
// The host has separate main and TX thread calls. A main turn can arrive
// before TX_COMPLETE. A fast completion can also precede publication.
static mlan_callbacks order_saved;
enum order_point { EarlyWorker, EarlyCompletion, DuringRelease, DuringDeferral };
static enum order_point order_inject;
static unsigned order_notices;

static mlan_status order_event(t_void *ctx,pmlan_event e)
{
    assert(ctx==&adapter && !locked && e && !e->event_len &&
           e->event_id==MLAN_EVENT_ID_DRV_DEFER_HANDLING);
    ++order_notices;
    return MLAN_STATUS_SUCCESS;
}

static void order_complete(void)
{
    assert(!locked && peer_tx.address && output_live && card.txbd_pending==1);
    const unsigned notices=order_notices;
    peer_tx.consumer=ring_position(peer_tx.posted);
    mlan_process_pcie_interrupt_cb(&adapter,TX_COMPLETE);
    assert(!locked && order_notices==notices+1 && !output_live && !peer_tx.address &&
           !card.txbd_pending && card.txbd_rdptr==peer_tx.consumer);
}

static mlan_status order_time(t_void *ctx,t_u64 *stamp)
{
    if (order_inject==EarlyCompletion && card.txbd_pending && !locked) {
        order_inject=EarlyWorker;
        order_complete();
    }
    return order_saved.moal_get_boot_ktime(ctx,stamp);
}

static mlan_status order_unlock(t_void *ctx,t_void *lock)
{
    const mlan_status result=order_saved.moal_spin_unlock(ctx,lock);
    if (order_inject==DuringRelease && card.txbd_pending && card.txbd_rdptr==card.txbd_wrptr) {
        assert(!output_live && !locked && !adapter.mlan_processing);
        order_inject=EarlyWorker;
        const unsigned posted=peer_tx.posted;
        assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS && !locked &&
               !adapter.mlan_processing && peer_tx.posted==posted);
    }
#ifdef ORCHARD_TX_RECEIPT
    const orchard_probe *p=adapter.orchard_probe_slot;
    if (order_inject==DuringDeferral && p && p->outbox.deferred) {
        order_inject=EarlyWorker;
        order_complete();
    }
#endif
    return result;
}

static void order_submit(orchard_probe *p,const orchard_aw_grant *g,unsigned i)
{
    dispatch_submit(p,g,i);
    t_u8 next[OrchardOutMax];
    __builtin_memcpy(next,peer_tx.ethernet,peer_tx.count);
    next[17]^=1;
    assert(peer_handoff_more(now,next,peer_tx.count));
}

#ifdef ORCHARD_PEER_RX_INFO
#include "peer_overlap.inc"
#endif

static void check_order(orchard_probe *p,const orchard_aw_grant *g,enum order_point when)
{
    const char *names[]={"early worker","early completion","split release","deferral"};
    unsigned retained=0;
    const unsigned start=peer_tx.posted,notices=order_notices,failed=peer_tx.failed;
    t_void *lock=adapter.pmlan_tx_lock;
    assert(!card.txbd_wrptr && !card.txbd_rdptr && !peer_tx.consumer);
    order_saved=adapter.callbacks;
    adapter.pmlan_tx_lock=&locked;
    adapter.callbacks.moal_recv_event=order_event;
    adapter.callbacks.moal_get_boot_ktime=order_time;
    adapter.callbacks.moal_spin_unlock=order_unlock;
    for (unsigned i=0;i<2*RingSize;++i) {
        order_submit(p,g,i);
        const unsigned first=peer_tx.posted+1;
        order_inject=when;
        assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS &&
               !locked && !adapter.mlan_processing && peer_tx.posted==first);
        if (when==EarlyWorker || when==DuringDeferral) {
            // Extra main turn with a real pending descriptor and no consumer progress.
            assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS && !locked &&
                   peer_tx.posted==first && p->out_sequence==(t_u16)(peer_tx.sequence+1));
        }
        if (when==DuringRelease || when==EarlyWorker) order_complete();
        assert(order_inject==EarlyWorker);
        peer_tx.ethernet[17]^=1;
        ++peer_tx.sequence;
        assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS && !locked &&
               !adapter.mlan_processing && p->outbox.state==OrchardOutEmpty);
        if (peer_tx.posted==first+1) {
            ++retained;
            order_complete();
        } else assert(peer_tx.posted==first);
        assert(!output_live && !card.txbd_pending && !adapter.data_sent);
    }
    adapter.pmlan_tx_lock=lock;
    adapter.callbacks=order_saved;
    assert(peer_tx.posted==start+2*RingSize+retained && peer_tx.failed==failed &&
           order_notices==notices+2*RingSize+retained && peer_tx.maps==peer_tx.unmaps &&
           !card.txbd_wrptr && !card.txbd_rdptr && !peer_tx.consumer);
    printf("Peer order: %u/%u second frames after %s. Host only.\n",retained,2*RingSize,
           names[when]);
#ifdef ORCHARD_TX_RECEIPT
    assert(retained==2*RingSize);
#else
    assert(!retained);
#endif
}

#ifdef ORCHARD_TX_DRAIN
static void check_read_fault(orchard_probe *p,const orchard_aw_grant *g)
{
    const unsigned start=peer_tx.posted,done=peer_tx.finished,failed=peer_tx.failed;
    t_void *lock=adapter.pmlan_tx_lock;
    order_saved=adapter.callbacks;
    adapter.pmlan_tx_lock=&locked;
    adapter.callbacks.moal_recv_event=order_event;
    assert(!card.txbd_wrptr && !card.txbd_rdptr && !peer_tx.consumer);
    for (unsigned i=0;i<2*RingSize;++i) {
        order_submit(p,g,i);
        drain_fault=1+(i&1);
        assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS && !locked && !adapter.mlan_processing);
        drain_fault=0;
        assert(!adapter.orchard_tx_posted && !adapter.orchard_tx_completed);
        assert(peer_tx.posted==start+i+1 && drain_reads==peer_tx.posted);
        assert(peer_tx.finished==done+i && card.txbd_pending==1 && peer_tx.maps==peer_tx.unmaps+1);
        const t_u16 sequence=p->out_sequence;
        if (i&2) order_complete();
        assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS && !locked && !adapter.mlan_processing);
        assert(p->outbox.state==OrchardOutEmpty && !p->outbox.pair_id && !p->outbox.posting);
        assert(peer_tx.posted==start+i+1 && p->out_sequence==sequence);
        if (!(i&2)) order_complete();
        assert(peer_tx.finished==done+i+1 && !adapter.orchard_tx_completed && !card.txbd_pending);
    }
    adapter.pmlan_tx_lock=lock;
    adapter.callbacks=order_saved;
    assert(peer_tx.failed==failed && peer_tx.maps==peer_tx.unmaps);
    assert(!card.txbd_wrptr && !card.txbd_rdptr && !peer_tx.consumer);
    printf("Peer drain: %u bad reads preserved first DMA and stopped the second frame. Host only.\n",2*RingSize);
}
#endif

#ifdef ORCHARD_TX_RECEIPT
#ifdef ORCHARD_TX_RECEIPT_TURNS
static void check_delayed_receipt(orchard_probe *p,const orchard_aw_grant *g)
{
    const unsigned start=peer_tx.posted,notices=order_notices,failed=peer_tx.failed;
    t_void *lock=adapter.pmlan_tx_lock;
    order_saved=adapter.callbacks;
    adapter.pmlan_tx_lock=&locked;
    adapter.callbacks.moal_recv_event=order_event;
    for (unsigned i=0;i<2*RingSize;++i) {
        order_submit(p,g,i);
        assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS && !locked && !adapter.mlan_processing);
        orchard_outbox *q=&p->outbox;
        const t_u64 id=q->pair_id, serial=q->frame.serial, end=q->frame.until_ns;
        const t_u16 sequence=p->out_sequence;
        const unsigned pending=2+(i&1),events=order_notices;
        assert(id && !q->deferred && q->frame.followed==1);
        for (unsigned n=1;n<=pending;++n) {
            assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS && !locked &&
                   !adapter.mlan_processing && peer_tx.posted==start+2*i+1 &&
                   order_notices==events && p->out_sequence==sequence && q->pair_id==id &&
                   q->state==OrchardOutReady && q->deferred==n && q->frame.followed==n+1 &&
                   q->frame.serial==serial+n && q->frame.until_ns==end &&
                   card.txbd_pending==1 && !adapter.orchard_tx_completed);
        }
        order_complete();
        peer_tx.ethernet[17]^=1;
        ++peer_tx.sequence;
        assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS && !locked && !adapter.mlan_processing &&
               peer_tx.posted==start+2*i+2 && q->state==OrchardOutEmpty);
        order_complete();
    }
    // Republish between two output callbacks without running egress.
    // Neither an identical reply nor a changed deadline can carry a
    // fresh (not yet posted) old-serial frame across the boundary.
    for (unsigned i=0;i<2;++i) {
        dispatch_submit(p,g,i);
        const t_u64 serial=p->publication.serial;
        if (i) --p->publication.until_ns;
        adapter.mlan_processing=MTRUE;
        orchard_worker_publish(&adapter);
        adapter.mlan_processing=MFALSE;
        assert(p->publication.serial==serial+1 && p->outbox.state==OrchardOutEmpty);
        dispatch_submit(p,g,i+2);
        assert(p->outbox.frame.serial==serial+1 && !card.txbd_pending);
        assert(orchard_out_move(&p->outbox,OrchardOutReady,OrchardOutReading));
        orchard_out_drop(&p->outbox,OrchardOutReading);
    }
    adapter.pmlan_tx_lock=lock;
    adapter.callbacks=order_saved;
    assert(order_notices==notices+4*RingSize && peer_tx.failed==failed &&
           peer_tx.maps==peer_tx.unmaps && !card.txbd_wrptr && !card.txbd_rdptr && !peer_tx.consumer);
    printf("Peer order: %u second frames after two or three pre-completion turns. Host only.\n",2*RingSize);
}
#endif

static void check_bad_order(orchard_probe *p,const orchard_aw_grant *g)
{
    const unsigned start=peer_tx.posted,notices=order_notices,failed=peer_tx.failed;
    t_void *lock=adapter.pmlan_tx_lock;
    order_saved=adapter.callbacks;
    adapter.pmlan_tx_lock=&locked;
    adapter.callbacks.moal_recv_event=order_event;
    assert(!card.txbd_wrptr && !card.txbd_rdptr && !peer_tx.consumer);
    for (unsigned i=0;i<2*RingSize;++i) {
        order_submit(p,g,i);
        assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS && !locked && !adapter.mlan_processing);
        orchard_outbox *q=&p->outbox;
        const t_u64 stamp=q->pair_id;
        const t_u16 sequence=p->out_sequence;
        assert(stamp && adapter.orchard_tx_posted==stamp && !adapter.orchard_tx_completed &&
               peer_tx.posted==start+i+1 && q->state==OrchardOutReady && q->frame.followed==1);
        const unsigned fault=i%16;
        if (fault<8) {
            order_complete();
            assert(adapter.orchard_tx_completed==stamp);
        } else {
            assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS && !locked && !adapter.mlan_processing);
            assert(q->state==OrchardOutReady && q->frame.followed==2 && q->deferred);
#ifdef ORCHARD_TX_RECEIPT_TURNS
            for (unsigned n=2;n<=OrchardReceiptDeferrals;++n) {
                assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS && !locked &&
                       !adapter.mlan_processing && peer_tx.posted==start+i+1 &&
                       q->state==OrchardOutReady && q->deferred==n && q->frame.followed==n+1);
            }
#endif
            if (fault!=8) order_complete();
        }
        switch (fault) {
        case 0: --adapter.orchard_tx_completed; break;
        case 1: --adapter.orchard_tx_posted; break;
        case 2: q->pair_id=(i&16)?0:q->pair_id-1; break;
        case 3: q->producer^=1; break;
        case 4: q->frame.after_tx=(i&16)?0:q->frame.after_tx-1; break;
        case 5: ++q->frame.revision; break;
        case 6: --q->frame.serial; break;
        case 7: ++q->frame.registration.association; break;
        case 8: break; // all allowed deferrals already used
        case 9: ++q->frame.policy; break;
        case 10: --q->frame.until_ns; break;
        case 11: q->frame.registration.bssid[3]^=1; break;
        case 12: q->frame.registration.local[1][4]^=1; break;
        case 13: q->frame.last_ns=q->frame.until_ns+1; break;
        case 14: --adapter.orchard_tx_completed; --adapter.orchard_tx_posted; break;
        case 15: q->deferred=0; break;
        }
        assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS && !locked && !adapter.mlan_processing);
        assert(q->state==OrchardOutEmpty && !q->pair_id && !q->deferred && !q->posting);
        assert(peer_tx.posted==start+i+1 && p->out_sequence==sequence);
        if (fault==8) order_complete();
        assert(!output_live && !card.txbd_pending && !adapter.data_sent);
    }
    adapter.pmlan_tx_lock=lock;
    adapter.callbacks=order_saved;
    assert(order_notices==notices+2*RingSize && peer_tx.failed==failed &&
           peer_tx.maps==peer_tx.unmaps && !card.txbd_wrptr && !card.txbd_rdptr && !peer_tx.consumer);
    printf("Peer order: %u blocked second frames after interruption. Host only.\n",2*RingSize);
}
#endif

static void check_burst(orchard_probe *p,const orchard_aw_grant *g)
{
    unsigned pairs=0,boundary=0;
    const unsigned start=peer_tx.posted,done=peer_tx.finished,maps=peer_tx.maps;
    assert(!card.txbd_wrptr && !card.txbd_rdptr && !peer_tx.consumer);
    for (unsigned i=0;i<BurstTurns;) {
        // Offset half the pairs so the first packet can wrap the ring too.
        const int pair=i<4*RingSize || (i>4*RingSize && i<=8*RingSize);
        dispatch_submit(p,g,pairs);
        if (pair) {
            t_u8 next[OrchardOutMax];
            __builtin_memcpy(next,peer_tx.ethernet,peer_tx.count);
            next[17]^=1;
            assert(peer_handoff_more(now,next,peer_tx.count));
            next[17]^=2;
            assert(!peer_handoff_more(now,next,peer_tx.count));
            __builtin_memset(next,0xcc,sizeof(next));
            ++pairs;
            if (i%RingSize==RingSize-1) ++boundary;
        }
        for (int part=0;part<=pair;++part) {
            if (part) {
                peer_tx.ethernet[17]^=1;
                ++peer_tx.sequence;
            }
            assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS && !locked);
            assert(!p->outbox.posting && !p->outbox.next.count);
            assert(peer_tx.posted==start+i+1 && peer_tx.maps==maps+i+1);
            assert(output_live && card.txbd_pending==1 && !adapter.mlan_processing);
            if (!part && pair) {
                assert(p->outbox.state==OrchardOutReady && p->outbox.frame.followed &&
                       p->outbox.frame.after_tx==card.txbd_wrptr+1);
                assert(!peer_handoff_more(now,peer_tx.ethernet,peer_tx.count));
            } else assert(p->outbox.state==OrchardOutEmpty);
            peer_tx.consumer=ring_position(++i);
            assert(wlan_pcie_send_data_complete(&adapter)==MLAN_STATUS_SUCCESS);
            assert(peer_tx.unmaps==peer_tx.maps && peer_tx.finished==done+i);
            assert(!output_live && !card.txbd_pending && !adapter.data_sent);
        }
    }
    assert(pairs==4*RingSize && boundary && !card.txbd_wrptr && !card.txbd_rdptr);
    printf("Peer burst: %u ordered pairs, %u first-frame wraps. Host only.\n",pairs,boundary);
    check_order(p,g,EarlyWorker);
    check_order(p,g,EarlyCompletion);
    check_order(p,g,DuringRelease);
#ifdef ORCHARD_TX_RECEIPT
    check_order(p,g,DuringDeferral);
#ifdef ORCHARD_TX_RECEIPT_TURNS
    check_delayed_receipt(p,g);
#endif
    check_bad_order(p,g);
#ifdef ORCHARD_PEER_RX_INFO
    check_overlap(p,g);
#endif
#ifdef ORCHARD_TX_DRAIN
    check_read_fault(p,g);
#endif
#endif
}
