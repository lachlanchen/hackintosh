// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#if !defined(ORCHARD_HOST_MAILBOX) || !defined(ORCHARD_PEER_FIXTURE)
#error "Isolated paired worker only"
#endif
#include "PeerWorker.h"
#include "PeerAnswer.h"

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
        __builtin_memcpy(p->bytes+offset,response.bytes,response.count);
    }
    if (!orchard_aw_slot(a,revision,&peer,&slot) ||
        !orchard_home_current(a,&peer,&slot,now,&now) ||
        !orchard_aw_slot(a,revision,&peer,&slot) || policy!=s->policy ||
        __builtin_memcmp(slot.bssid,r->bssid,6) || now<slot.start_ns ||
        now>slot.end_ns-slot.worst_ns || __builtin_memcmp(a->priv[0]->curr_addr,r->local[0],6) ||
        __atomic_load_n(&s->publication_state,__ATOMIC_ACQUIRE)!=&p->state) goto done;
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
    if (!s->local.revision || !p || !p->original || !p->retired || !p->original->retired ||
        orchard_worker_history(p,a,p->token)!=ORCHARD_MATCHED ||
        orchard_worker_history(p->original,a,p->original->token)!=ORCHARD_MATCHED ||
        p->result.probe!=p->token || p->original->result.probe!=p->original->token ||
        !orchard_registration_renewed(&p->original->result,&p->result,p->bound_ns) ||
        !orchard_worker_continuity(p,a)) return;
    if (prior && prior!=&p->publication.state) return;
    __atomic_store_n(&s->publication_state,&p->publication.state,__ATOMIC_RELEASE);
    if (!orchard_aw_publish(a,&p->publication,&p->result) ||
        orchard_worker_history(p,a,p->token)!=ORCHARD_MATCHED ||
        !orchard_worker_continuity(p,a) ||
        __atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE)!=p) orchard_withdraw(&p->publication);
}
