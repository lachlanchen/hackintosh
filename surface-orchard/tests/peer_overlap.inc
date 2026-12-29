// SPDX-License-Identifier: GPL-2.0-only
// Simulate the independent main call and optional completion during
// mbuf_copydata. Use the actual output callback, MLAN pump and PCIe slots.
extern int peer_handoff_overlap(t_u64,const t_u8 *,unsigned,void (*)(void),unsigned);
static unsigned overlap_first;
static int finish_early;
#ifdef ORCHARD_TX_OVERLAP
static unsigned overlap_fault;
static orchard_outbox *overlap_q;
#endif

static void overlap_main(void)
{
    assert(!locked && !adapter.mlan_processing && !card.txbd_pending);
    assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS);
    assert(peer_tx.posted==overlap_first && output_live && !adapter.mlan_processing);
    if (finish_early) order_complete();
#ifdef ORCHARD_TX_OVERLAP
    orchard_outbox *q=overlap_q;
    assert(q->state==OrchardOutReady && q->awaiting && q->copying==OrchardCopyHeld &&
           q->mapped && q->pair_id && q->frame.followed==1 && !q->posting);
    switch (overlap_fault) {
    case 5: q->pair_id=0; break;
    case 6: ++q->frame.revision; break;
    case 7: --q->frame.until_ns; break;
    case 8: q->frame.last_ns=UINT64_MAX; break;
    case 9: q->frame.followed=0; break;
    case 10: q->frame.after_tx=0; break;
    case 11: q->mapped=0; break;
    case 12: q->deferred=1; break;
    case 13: q->posting=1; break;
    case 14: q->awaiting=0; break;
    case 15: q->next.count=OrchardOutMin; break;
    case 16:
        assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS &&
               peer_tx.posted==overlap_first && q->state==OrchardOutEmpty);
        break;
    }
#endif
}

static void check_overlap(orchard_probe *p,const orchard_aw_grant *g)
{
    const unsigned start=peer_tx.posted,notices=order_notices,failed=peer_tx.failed;
    t_void *lock=adapter.pmlan_tx_lock;
    assert(!card.txbd_wrptr && !card.txbd_rdptr && !peer_tx.consumer);
    order_saved=adapter.callbacks;
    adapter.pmlan_tx_lock=&locked;
    adapter.callbacks.moal_recv_event=order_event;
    unsigned totals[2]={0};
    unsigned attempts=4*RingSize;
#ifdef ORCHARD_TX_OVERLAP
    attempts+=2*RingSize;
    overlap_q=&p->outbox;
#endif
    for (unsigned i=0;i<attempts;++i) {
        dispatch_submit(p,g,i);
        t_u8 bytes[OrchardOutMax];
        __builtin_memcpy(bytes,peer_tx.ethernet,peer_tx.count);
        bytes[17]^=1;
        overlap_first=peer_tx.posted+1;
        finish_early=i>=2*RingSize;
        unsigned failed_copy=0;
#ifdef ORCHARD_TX_OVERLAP
        overlap_fault=i>=4*RingSize ? 1+i%16 : 0;
        if (overlap_fault) finish_early=(i/16)&1;
        if (overlap_fault==1) failed_copy=1;
        if (overlap_fault==2) bytes[17]^=1; // exact duplicate
        if (overlap_fault==3) bytes[6]^=1;
        if (overlap_fault==4) bytes[12]^=1;
#endif
        int kept=peer_handoff_overlap(now,bytes,peer_tx.count,overlap_main,failed_copy);
#ifdef ORCHARD_TX_OVERLAP
        assert(kept==!overlap_fault && p->outbox.copying==OrchardCopyIdle);
        for (unsigned k=0;k<sizeof(p->outbox.scratch);++k) assert(!p->outbox.scratch[k]);
#endif
        if (!finish_early) order_complete();
        peer_tx.ethernet[17]^=1;
        ++peer_tx.sequence;
        assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS && !locked &&
               !adapter.mlan_processing && p->outbox.state==OrchardOutEmpty);
        assert(peer_tx.posted==overlap_first+kept);
        if (kept) {
            ++totals[finish_early];
            order_complete();
        }
        assert(!card.txbd_pending && !output_live && !adapter.data_sent);
    }
    adapter.pmlan_tx_lock=lock;
    adapter.callbacks=order_saved;
    unsigned sent=attempts+totals[0]+totals[1];
    assert(peer_tx.posted==start+sent && peer_tx.failed==failed &&
           order_notices==notices+sent && !card.txbd_wrptr && !card.txbd_rdptr);
    printf("Peer copy overlap: %u/%u pending, %u/%u completed before handoff. Host only.\n",
           totals[0],2*RingSize,totals[1],2*RingSize);
#ifdef ORCHARD_TX_OVERLAP
    assert(totals[0]==2*RingSize && totals[1]==2*RingSize);
    printf("Peer copy overlap: %u refusals, no first-frame replay. Host only.\n",2*RingSize);
#else
    assert(!totals[0] && !totals[1]);
#endif
}
