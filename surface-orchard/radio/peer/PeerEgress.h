// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerTarget.h"
#if !defined(ORCHARD_HOST_MAILBOX) || !defined(ORCHARD_PEER_CORE)
#error "No peer transmission from the station build"
#endif
#include "PeerWorker.h"
#include "PeerTransmit.h"
#ifdef ORCHARD_TX_RECEIPT
#include "PeerTxReceipt.h"
#endif
#include "mlan_wmm.h"
#include "mlan_11h.h"

/* Only the MLAN main worker may consult a live adapter. The registration
 * records do not authorize a transmission. The predicted home slot, six
 * confirmed controls and the independently supplied local slot must agree. */
static inline int orchard_data_agreement(mlan_adapter *a,orchard_probe *p,
                                         t_u64 policy,t_u64 revision,t_u64 *now)
{
    const orchard_aw_state *s=&a->orchard_aw;
    const orchard_peer_binding *peer=&s->remote.peer;
    const orchard_aw_grant *g=&p->prediction.target.grant;
    const orchard_home_slot *slot=&s->remote.slot;
    return a->mlan_processing==MTRUE && !a->surprise_removed && !a->pending_clean &&
        orchard_worker_pair(p,a) && orchard_clock_now(a,now) && orchard_worker_pair(p,a) &&
        __atomic_load_n(&s->publication_state,__ATOMIC_ACQUIRE)==&p->publication.state &&
        __atomic_load_n(&s->prediction,__ATOMIC_ACQUIRE)==&p->prediction.target &&
        __atomic_load_n(&s->change_phase,__ATOMIC_ACQUIRE)==&p->change.phase &&
        orchard_aw_settled(s) && s->policy==policy && s->local.revision==revision &&
        orchard_aw_same_peer(peer,&g->peer) && !__builtin_memcmp(s->remote.master,g->master,6) &&
        slot->association==g->slot.association && slot->channel==g->slot.channel &&
        slot->start_ns==g->slot.start_ns && slot->end_ns==g->slot.end_ns &&
        slot->worst_ns==g->slot.worst_ns && !__builtin_memcmp(slot->bssid,g->slot.bssid,6) &&
        orchard_home_usable(a,peer,slot) && !__builtin_memcmp(peer->local,p->result.local[1],6) &&
        !__builtin_memcmp(a->priv[0]->curr_addr,p->result.local[0],6) &&
        !__builtin_memcmp(s->remote.slot.bssid,p->result.bssid,6);
}

static inline int orchard_egress_current(mlan_adapter *a,orchard_probe *p)
{
    t_u64 now=0;
    const orchard_peer_frame_copy *f=&p->outbox.frame;
    return orchard_data_agreement(a,p,f->policy,f->revision,&now) &&
        orchard_out_current(&p->outbox,OrchardOutReading,&p->publication,&p->result,now);
}

#ifdef ORCHARD_PEER_TX_YIELD
/* The worker runs before TX completion processing. When one descriptor
 * blocks this pass, retain only the original owned copy for one later turn.
 * No wake, reservation, sequence allocation or extension of the home slot. */
static __attribute__((noinline)) int orchard_peer_yield_once(mlan_adapter *a,orchard_probe *p)
{
    orchard_outbox *q=&p->outbox;
    orchard_peer_frame_copy *f=&q->frame;
    const mlan_pcie_card *c=a->pcard_pcie;
    const int eligible=a->card_type==CARD_TYPE_PCIE8897 && c && c->reg &&
        !c->reg->use_adma && !c->txbd_flush && c->txrx_bd_size==MAX_TXRX_BD &&
        !a->driver_status && !a->pending_clean && !a->surprise_removed &&
        !__atomic_load_n(&a->orchard_rx_due,__ATOMIC_ACQUIRE);
#ifdef ORCHARD_TX_RECEIPT
    if (q->pair_id || q->mapped || q->deferred) {
        const int receipt=eligible ? orchard_pair_status(a,q) : OrchardPairInvalid;
        if (receipt==OrchardPairDone && f->followed==1+q->deferred) return 0;
        // A main call may precede the independent TX completion.
        // Do not queue another call here; the interrupt provides that wake.
#ifdef ORCHARD_TX_RECEIPT_TURNS
        if (orchard_receipt_defer(q,receipt)) {
#else
        if (receipt==OrchardPairWaiting && f->followed==1 && !q->deferred) {
            q->deferred=1;
#endif
            if (orchard_out_move(q,OrchardOutReading,OrchardOutReady)) return 1;
        }
        orchard_out_drop(q,OrchardOutReading);
        return 1;
    }
#endif
    if (f->after_tx) {
        const t_u32 expected=(t_u32)f->after_tx-1;
        if (eligible && !c->txbd_pending && c->txbd_rdptr==expected && c->txbd_wrptr==expected)
            return 0;
        orchard_out_drop(q,OrchardOutReading);
        return 1;
    }
    if (!eligible || c->txbd_pending!=1) return 0;
    const t_u32 mask=MAX_TXRX_BD-1,roll=c->reg->txrx_rw_ptr_rollover_ind;
    const t_u32 rd=c->txbd_rdptr,index=rd&mask;
    if (!roll || (roll&(roll-1)) || (roll&mask) || (rd&~(mask|roll)) ||
        !c->txbd_ring[index] || !c->tx_buf_list[index]) return 0;
    const t_u32 next=index==mask ? ((rd&roll)^roll) : rd+1;
    if (next!=c->txbd_wrptr || next>=0xffffu) return 0;
#ifdef ORCHARD_PEER_PASS
    const orchard_aw_grant *g=&a->orchard_aw.remote;
    __builtin_memcpy(f->remote,g->peer.remote,6);
    __builtin_memcpy(f->master,g->master,6);
    f->start_ns=g->slot.start_ns;
    f->end_ns=g->slot.end_ns;
    f->budget_ns=g->slot.worst_ns;
#endif
    f->after_tx=(uint16_t)(next+1);
    if (!orchard_out_move(q,OrchardOutReading,OrchardOutReady))
        orchard_out_drop(q,OrchardOutReading); /* concurrent close */
    return 1;
}
#endif

#ifdef ORCHARD_PEER_BURST
/* The first packet must actually reach its own empty ring slot in this
 * pass. Publication checks that receipt before moving the second packet
 * to the next serial. A blocked first packet gets no second time window. */
static __attribute__((noinline)) int orchard_burst_hold(mlan_adapter *a,
        orchard_outbox *q,orchard_tx_packet *tx)
{
    orchard_peer_frame_copy *f=&q->frame;
    const mlan_pcie_card *c=a->pcard_pcie;
    if (!tx || !tx->origin || q->posting || f->after_tx || f->followed ||
#ifdef ORCHARD_TX_OVERLAP
        q->awaiting || (q->next.count && q->next.count<OrchardOutMin) || q->next.count>OrchardOutMax ||
#else
        q->next.count<OrchardOutMin || q->next.count>OrchardOutMax ||
#endif
        a->card_type!=CARD_TYPE_PCIE8897 || !c || !c->reg || c->reg->use_adma ||
        c->txbd_flush || c->txrx_bd_size!=MAX_TXRX_BD || c->txbd_pending ||
        c->txbd_rdptr!=c->txbd_wrptr) return 0;
    const t_u32 mask=MAX_TXRX_BD-1,roll=c->reg->txrx_rw_ptr_rollover_ind;
    const t_u32 rd=c->txbd_rdptr,index=rd&mask;
    if (!roll || (roll&(roll-1)) || (roll&mask) || (rd&~(mask|roll)) ||
        !c->txbd_ring[index] || c->tx_buf_list[index]) return 0;
    const t_u32 next=index==mask ? ((rd&roll)^roll) : rd+1;
    if (rd>0xffffu || next>=0xffffu) return 0;
#ifdef ORCHARD_TX_RECEIPT
    if (q->pair_id || tx->pair_id || a->orchard_tx_issued==UINT64_MAX) return 0;
#ifdef ORCHARD_TX_OVERLAP
    if (!q->next.count) {
        uint32_t open=OrchardCopyOpen;
        if (!__atomic_compare_exchange_n(&q->copying,&open,OrchardCopyHeld,0,
                                         __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) return 0;
        q->awaiting=1;
    }
#endif
    q->pair_id=tx->pair_id=++a->orchard_tx_issued;
#endif
    const orchard_aw_grant *g=&a->orchard_aw.remote;
    __builtin_memcpy(f->remote,g->peer.remote,6);
    __builtin_memcpy(f->master,g->master,6);
    f->start_ns=g->slot.start_ns;
    f->end_ns=g->slot.end_ns;
    f->budget_ns=g->slot.worst_ns;
    f->after_tx=(uint16_t)(next+1);
    q->posting=(uintptr_t)&tx->packet;
    q->producer=(uint16_t)rd;
    q->sequence=tx->sequence;
#ifdef ORCHARD_TX_OVERLAP
    // Keep the original bytes only for duplicate detection. No access
    // to the producer's scratch buffer or another mbuf on this worker.
    if (q->awaiting) return orchard_out_move(q,OrchardOutReading,OrchardOutReady);
#endif
    f->count=q->next.count;
    __builtin_memset(f->bytes,0,sizeof(f->bytes));
    __builtin_memcpy(f->bytes,q->next.bytes,f->count);
    __builtin_memset(&q->next,0,sizeof(q->next));
    return orchard_out_move(q,OrchardOutReading,OrchardOutReady);
}

/* A later occupant of the same software allocation is not a receipt.
 * Require the first frame to pass the real post-map checks as well. */
static inline void orchard_burst_result(mlan_adapter *a,const orchard_tx_packet *tx,int mapped)
{
    orchard_probe *p=__atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE);
    if (!p || !tx->origin || p->token!=tx->origin ||
        !orchard_out_move(&p->outbox,OrchardOutReady,OrchardOutReading)) return;
    orchard_outbox *q=&p->outbox;
    if (q->posting==(uintptr_t)&tx->packet) {
        if (!mapped || q->mapped || !a->pcard_pcie || q->sequence!=tx->sequence ||
#ifdef ORCHARD_TX_RECEIPT
            !tx->pair_id || tx->pair_id!=q->pair_id || tx->pair_id!=a->orchard_tx_issued ||
#endif
            q->producer!=a->pcard_pcie->txbd_wrptr ||
            q->frame.policy!=tx->policy || q->frame.revision!=tx->revision) {
            orchard_out_drop(q,OrchardOutReading);
            return;
        }
        q->mapped=1;
    }
    if (!orchard_out_move(q,OrchardOutReading,OrchardOutReady))
        orchard_out_drop(q,OrchardOutReading);
}
#endif

/* Take at most one frame per pass. No callback retains the network stack's
 * storage. The returned packet uses the same allocation as the MOAL TX
 * completion and can only target the verified secondary role. */
static inline orchard_tx_packet *orchard_worker_packet(mlan_adapter *a)
{
    if (!a || a->mlan_processing!=MTRUE) return 0;
    orchard_probe *p=__atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE);
    if (!p || !orchard_out_move(&p->outbox,OrchardOutReady,OrchardOutReading)) return 0;
#ifdef ORCHARD_PEER_BURST
#ifdef ORCHARD_TX_OVERLAP
    if (p->outbox.awaiting) {
        // The copy did not finish in this turn. Never resubmit the first frame.
        orchard_out_drop(&p->outbox,OrchardOutReading);
        return 0;
    }
#endif
    if (p->outbox.posting) {
        // No validated publication since the first submission.
        orchard_out_drop(&p->outbox,OrchardOutReading);
        return 0;
    }
#endif
    orchard_peer_frame_copy *f=&p->outbox.frame;
    orchard_tx_packet *tx=0;
    t_u8 *storage=0;
    if (f->count>=OrchardOutMin && f->count<=OrchardOutMax && a->callbacks.moal_malloc &&
        a->callbacks.moal_mfree && a->pmoal_handle && orchard_egress_current(a,p)) {
#ifdef ORCHARD_PEER_TX_YIELD
        if (orchard_peer_yield_once(a,p)) return 0;
#endif
        const t_u32 size=MLAN_MIN_DATA_HEADER_LEN+f->count+16;
        const t_u32 allocation=sizeof(*tx)+DMA_ALIGNMENT-1+size;
        if (a->callbacks.moal_malloc(a->pmoal_handle,allocation,MLAN_MEM_DEF,&storage)==MLAN_STATUS_SUCCESS &&
            storage && !((t_ptr)storage%__alignof__(orchard_tx_packet)) && orchard_egress_current(a,p)) {
            orchard_tx_packet *candidate=(orchard_tx_packet *)storage;
            t_ptr start=((t_ptr)(candidate+1)+DMA_ALIGNMENT-1)&~((t_ptr)DMA_ALIGNMENT-1);
            __builtin_memset(candidate,0,sizeof(*candidate));
            const orchard_peer_binding peer=a->orchard_aw.remote.peer;
            const t_u64 floor=f->last_ns;
            if (orchard_peer_encode(candidate,a,(t_u8 *)start,size,&peer,f->revision,
                                    p->out_sequence,f->bytes,f->count) &&
                candidate->admitted_ns>=floor && orchard_egress_current(a,p) &&
                f->last_ns>=candidate->admitted_ns) {
                candidate->origin=p->token;
                candidate->policy=f->policy;
                candidate->handed_ns=f->last_ns;
                candidate->until_ns=f->until_ns;
                ++p->out_sequence;
                tx=candidate;
            }
        }
        if (storage && !tx) a->callbacks.moal_mfree(a->pmoal_handle,storage);
    }
#ifdef ORCHARD_PEER_BURST
#ifdef ORCHARD_TX_OVERLAP
    if ((p->outbox.next.count ||
         __atomic_load_n(&p->outbox.copying,__ATOMIC_ACQUIRE)==OrchardCopyOpen) &&
        orchard_burst_hold(a,&p->outbox,tx)) return tx;
#else
    if (p->outbox.next.count && orchard_burst_hold(a,&p->outbox,tx)) return tx;
#endif
#endif
    orchard_out_drop(&p->outbox,OrchardOutReading);
    return tx;
}

/* Apple's SNAP payload is not an associated-STA frame. WMM immediately
 * completes it with failure on the disconnected secondary, even though
 * mlan_send_packet returns PENDING. Use that role's non-aggregating queue
 * only on an idle station. Never change the role's authorization flags. */
static inline int orchard_peer_queue_idle(mlan_adapter *a)
{
    const mlan_pcie_card *card=a->pcard_pcie;
    if (a->mlan_processing!=MTRUE || a->priv_num!=2 || !a->priv[0] || !a->priv[1] ||
        a->card_type!=CARD_TYPE_PCIE8897 || !card || !card->reg || card->reg->use_adma ||
        wlan_copy_on_tx_enabled(a) || !a->pmlan_pcie_lock || !a->pmlan_cmd_lock ||
        !a->callbacks.moal_send_packet_complete || !a->callbacks.moal_spin_lock ||
        !a->callbacks.moal_spin_unlock || !a->callbacks.moal_map_memory ||
        !a->callbacks.moal_unmap_memory || !a->callbacks.moal_write_reg ||
        !a->callbacks.moal_read_reg || !a->ops.host_to_card ||
        !a->bypass_pkt_count.plock || !a->priv[0]->bypass_txq.plock ||
        !a->priv[1]->bypass_txq.plock || !a->priv[0]->wmm.tx_pkts_queued.plock ||
        !a->priv[1]->wmm.tx_pkts_queued.plock || a->driver_status || a->data_sent ||
        a->curr_cmd || a->cmd_sent || a->event_received || a->cmd_resp_received ||
        a->pm_wakeup_fw_try || a->delay_null_pkt || a->vdll_ctrl.pending_block ||
        a->tp_state_on || a->tp_state_drop_point || card->txbd_pending || card->txbd_flush ||
        card->txbd_wrptr!=card->txbd_rdptr || card->txrx_bd_size!=MAX_TXRX_BD) return 0;
    const t_u32 index=card->txbd_wrptr&(MAX_TXRX_BD-1);
    return card->txbd_ring[index] && !card->tx_buf_list[index] &&
        !wlan_is_tdls_link_chan_switching(a->tdls_status) &&
        !wlan_11h_radar_detected_tx_blocked(a) && !wlan_is_cmd_pending(a) &&
        wlan_bypass_tx_list_empty(a) && wlan_wmm_lists_empty(a);
}

static inline void orchard_worker_egress(mlan_adapter *a)
{
    orchard_tx_packet *tx=orchard_worker_packet(a);
    if (!tx) return;
    if (tx->port!=1 || !tx->origin || !orchard_peer_queue_idle(a) ||
        !orchard_tx_route(a,&tx->packet,MNULL)) {
#ifdef ORCHARD_PEER_BURST
        orchard_burst_result(a,tx,0);
#endif
        a->callbacks.moal_mfree(a->pmoal_handle,(t_u8 *)tx);
        return;
    }
    tx->packet.flags|=MLAN_BUF_FLAG_MOAL_TX_BUF;
    wlan_add_buf_bypass_txqueue(a,&tx->packet);
}

/* The mapping callback can sleep. Check again while we can still unmap
 * without touching the shared TX/RX doorbell. No locks across callbacks. */
static inline int orchard_peer_mapped(mlan_adapter *a,mlan_buffer *packet,
                                      const t_u8 *base,t_u32 length,t_ptr origin)
{
    const orchard_tx_packet *tx=orchard_tx_owned(a->pmoal_handle,packet);
    if (!tx || tx->port!=1 || tx->origin!=origin || !packet->buf_pa ||
        length!=packet->data_len || !a->priv[1] || a->pending_clean || a->surprise_removed ||
        !orchard_tx_descriptor(a->priv[1],packet,base)) return 0;
    orchard_probe *p=__atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE);
    // The lower-level ring fixture has no worker, registration or prediction.
    if (!origin) return !p && !__atomic_load_n(&a->orchard_aw.prediction,__ATOMIC_ACQUIRE);
    if (!p || origin!=p->token || !orchard_peer_queue_idle(a)) return 0;
    t_u64 now=0;
    const int ok=orchard_data_agreement(a,p,tx->policy,tx->revision,&now) &&
        tx->handed_ns>=tx->admitted_ns && now>=tx->handed_ns && now<=tx->until_ns &&
        now<tx->home.end_ns && tx->home.worst_ns<=tx->home.end_ns-now &&
        !__atomic_load_n(&a->orchard_rx_due,__ATOMIC_ACQUIRE);
#ifdef ORCHARD_PEER_BURST
    orchard_burst_result(a,tx,ok);
#endif
    return ok;
}
