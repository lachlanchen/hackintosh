// SPDX-License-Identifier: GPL-2.0-only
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
}
