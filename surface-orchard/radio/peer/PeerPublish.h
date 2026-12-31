// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerTarget.h"
#if !defined(ORCHARD_HOST_MAILBOX) || !defined(ORCHARD_PEER_CORE)
#error "Isolated paired worker only"
#endif
#include "PeerWorker.h"
#include "PeerAnswer.h"
#ifdef ORCHARD_TX_RECEIPT
#include "PeerTxReceipt.h"
#endif

#ifdef ORCHARD_PEER_PASS
/* The normal MLAN loop withdraws the reply after egress, even when TX
 * completion is one turn away. Only its publisher can move a held frame
 * to the immediately following, identical agreement. No reader retries,
 * spins, changes the slot or accesses a descriptor here. */
static __attribute__((noinline)) void orchard_follow_completion(
    mlan_adapter *a,orchard_publication *pub,t_u64 previous)
{
    orchard_probe *p=__atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE);
    if (!p || pub!=&p->publication || !orchard_worker_pair(p,a)) return;
    orchard_outbox *q=&p->outbox;
    if (!orchard_out_move(q,OrchardOutReady,OrchardOutReading)) return;
    orchard_peer_frame_copy *f=&q->frame;
    const orchard_aw_grant *g=&a->orchard_aw.remote;
#ifdef ORCHARD_TX_RECEIPT_TURNS
    // The publisher still owns the reply gate. A stale serial that
    // cannot follow must not block new output after the gate opens.
    if (!previous || !f->serial || f->serial>=pub->serial) {
        orchard_out_drop(q,OrchardOutReading);
        return;
    }
#endif
#ifdef ORCHARD_TX_RECEIPT
    if (q->posting || q->mapped || q->pair_id || q->deferred) {
        const int first=q->posting && !q->deferred && !f->followed;
#ifdef ORCHARD_TX_RECEIPT_TURNS
        const int late=!q->posting && q->deferred && f->followed==q->deferred;
#else
        const int late=!q->posting && q->deferred==1 && f->followed==1;
#endif
        if ((!first && !late) || orchard_pair_status(a,q)==OrchardPairInvalid) {
            orchard_out_drop(q,OrchardOutReading);
            return;
        }
        q->posting=0;
        q->sequence=0;
    }
#ifdef ORCHARD_TX_RECEIPT_TURNS
    const int follow=!f->followed || (q->pair_id && q->deferred==f->followed);
#else
    const int follow=!f->followed || (q->pair_id && q->deferred && f->followed==1);
#endif
    if (f->after_tx && follow && f->serial && f->serial+1==pub->serial &&
#else
#ifdef ORCHARD_PEER_BURST
    if (q->posting) {
        const mlan_pcie_card *c=a->pcard_pcie;
        // Compare the buffer identity without borrowing or dereferencing
        // the descriptor. Only actual consumer progress permits egress.
        if (!q->mapped || !c || !c->reg || c->reg->use_adma || c->txbd_flush ||
            c->txrx_bd_size!=MAX_TXRX_BD || c->txbd_pending!=1 ||
            c->txbd_rdptr!=q->producer || c->txbd_wrptr+1!=f->after_tx ||
            (uintptr_t)c->tx_buf_list[c->txbd_rdptr&(MAX_TXRX_BD-1)]!=q->posting) {
            orchard_out_drop(q,OrchardOutReading);
            return;
        }
        q->posting=0;
        q->mapped=0;
        q->producer=q->sequence=0;
    }
#endif
    if (f->after_tx && !f->followed && f->serial && f->serial+1==pub->serial &&
#endif
        f->policy==pub->policy && f->revision==pub->revision && f->observed_ns==previous &&
        previous<=f->last_ns && f->last_ns<=pub->observed_ns &&
        pub->observed_ns<=pub->until_ns && pub->until_ns==f->until_ns &&
        orchard_registration_same(&f->registration,&pub->registration) &&
        f->registration.sampled_ns==pub->registration.sampled_ns &&
        !__builtin_memcmp(f->master,g->master,6) && !__builtin_memcmp(f->remote,g->peer.remote,6) &&
        f->start_ns==g->slot.start_ns && f->end_ns==g->slot.end_ns && f->budget_ns==g->slot.worst_ns &&
        __atomic_load_n(&pub->state,__ATOMIC_ACQUIRE)==OrchardReplyReady) {
#ifdef ORCHARD_TX_RECEIPT
        ++f->followed;
#else
        f->followed=1;
#endif
        f->serial=pub->serial;
        f->last_ns=f->observed_ns=pub->observed_ns;
#ifdef ORCHARD_TX_RECEIPT_TURNS
    } else {
        orchard_out_drop(q,OrchardOutReading);
        return;
#endif
    }
    if (!orchard_out_move(q,OrchardOutReading,OrchardOutReady))
        orchard_out_drop(q,OrchardOutReading);
}
#endif

/* Called only with MLAN's main processing token, outside spin locks.
 * The worker alone follows adapter pointers. The gate sees one coherent
 * set of six normalized records or no records at all. */
static inline int orchard_aw_publish(mlan_adapter *a,orchard_publication *p,
                                     const orchard_peer_registration *r)
{
    orchard_withdraw(p);
    if (!a || a->mlan_processing!=MTRUE || !orchard_registration_valid(r) ||
        r->adapter!=(uintptr_t)a || !orchard_reply_take(p)) return 0;
    orchard_aw_state *s=&a->orchard_aw;
    const orchard_peer_binding peer=s->remote.peer;
    const t_u64 policy=s->policy,revision=s->local.revision;
    orchard_home_slot slot;
    t_u64 now=p->last_ns;
    int ok=0;
#ifdef ORCHARD_PEER_PASS
    const t_u64 previous=p->observed_ns;
    int same=previous && p->serial && p->revision==revision && p->policy==policy &&
        orchard_registration_same(&p->registration,r) && p->registration.sampled_ns==r->sampled_ns;
#endif
    __atomic_store_n(&p->state,OrchardReplyBuilding,__ATOMIC_RELEASE);
    if (__atomic_load_n(&s->publication_state,__ATOMIC_ACQUIRE)!=&p->state ||
        p->serial>=(UINT64_MAX>>6) || !policy || !revision ||
        peer.epoch[0]!=r->epoch[0] || peer.epoch[1]!=r->epoch[1] ||
        peer.association!=r->association || peer.channel!=r->channel ||
        __builtin_memcmp(peer.local,r->local[1],6) ||
        !orchard_neighbor(a,&peer) || __builtin_memcmp(a->priv[0]->curr_addr,r->local[0],6))
        goto done;
    if (now<r->sampled_ns) now=r->sampled_ns;
    for (unsigned bit=1;bit<=OrchardSyncSequence;bit<<=1) {
        const enum orchard_sync_key key=(enum orchard_sync_key)bit;
        const unsigned offset=orchard_reply_offset(key);
        orchard_sync_request response;
        if (!orchard_aw_answer_at(a,&peer,policy,revision,key,&response,&now) ||
            response.key!=key || !response.count || response.count!=orchard_sync_size(key) ||
            response.count>OrchardReplyBytes-offset ||
            __atomic_load_n(&p->state,__ATOMIC_ACQUIRE)!=OrchardReplyBuilding) goto done;
#ifdef ORCHARD_PEER_PASS
        if (same && __builtin_memcmp(p->bytes+offset,response.bytes,response.count)) same=0;
#endif
        __builtin_memcpy(p->bytes+offset,response.bytes,response.count);
    }
    if (!orchard_aw_slot(a,revision,&peer,&slot) ||
        !orchard_home_current(a,&peer,&slot,now,&now) ||
        !orchard_aw_slot(a,revision,&peer,&slot) || policy!=s->policy ||
        __builtin_memcmp(slot.bssid,r->bssid,6) || now<slot.start_ns ||
        now>slot.end_ns-slot.worst_ns || __builtin_memcmp(a->priv[0]->curr_addr,r->local[0],6) ||
        __atomic_load_n(&s->publication_state,__ATOMIC_ACQUIRE)!=&p->state) goto done;
#ifdef ORCHARD_PEER_PASS
    if (p->until_ns!=slot.end_ns-slot.worst_ns) same=0;
#endif
    p->registration=*r;
    ++p->serial;
    p->revision=revision;
    p->policy=policy;
    p->last_ns=p->observed_ns=now;
    p->until_ns=slot.end_ns-slot.worst_ns;
    {
        uint32_t expected=OrchardReplyBuilding;
        ok=__atomic_compare_exchange_n(&p->state,&expected,OrchardReplyReady,0,
                                       __ATOMIC_RELEASE,__ATOMIC_RELAXED);
#ifdef ORCHARD_PEER_PASS
#ifdef ORCHARD_TX_RECEIPT_TURNS
        if (ok) orchard_follow_completion(a,p,same ? previous : 0);
#else
        if (ok && same) orchard_follow_completion(a,p,previous);
#endif
#endif
    }
done:
    if (!ok) orchard_withdraw(p);
    orchard_reply_drop(p);
    return ok;
}

/* The second readback is a lifetime anchor, not permission to use its
 * old timestamp for a new interval. Recheck the active ports and clocks
 * every time. A changed policy or main-loop pass withdraws the answer. */
static inline void orchard_worker_publish(mlan_adapter *a)
{
    orchard_aw_state *s=&a->orchard_aw;
    t_u32 *prior=__atomic_load_n(&s->publication_state,__ATOMIC_ACQUIRE);
    orchard_aw_withdraw(s);
    orchard_probe *p=__atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE);
    if (!s->local.revision || !orchard_aw_settled(s) || !orchard_worker_pair(p,a)) return;
    if (prior && prior!=&p->publication.state) return;
    __atomic_store_n(&s->publication_state,&p->publication.state,__ATOMIC_RELEASE);
    if (!orchard_aw_publish(a,&p->publication,&p->result) ||
        orchard_worker_history(p,a,p->token)!=ORCHARD_MATCHED ||
        !orchard_worker_continuity(p,a) ||
        __atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE)!=p) orchard_withdraw(&p->publication);
#ifdef ORCHARD_PEER_FOLLOW
    else if (__atomic_load_n(&p->prediction.follow.state,__ATOMIC_ACQUIRE)==OrchardFollowTaken)
        orchard_follow_note(&p->prediction.follow,OrchardSawReply);
#endif
}
