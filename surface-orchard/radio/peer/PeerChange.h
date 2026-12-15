// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#if !defined(ORCHARD_HOST_MAILBOX) || !defined(ORCHARD_PEER_FIXTURE)
#error "Isolated paired worker only"
#endif
#include "PeerOpportunity.h"
#include "PeerPublication.h"

/* One non-recycled renewal owns one mailbox. Gate and MLAN never wait
 * for each other. A failed or superseded operation cancels the policy,
 * not the station. Only MLAN can bind an independently timed neighbor. */
typedef struct {
    t_u32 busy,phase;
    t_u64 ticket,last_ns,until_ns,policy;
    orchard_aw_grant target;
    t_u8 country[2],seen;
    orchard_peer_registration registration;
    orchard_sync_request request;
} orchard_change;

static inline int orchard_change_take(orchard_change *c)
{
    return c && !__atomic_exchange_n(&c->busy,1,__ATOMIC_ACQUIRE);
}

static inline void orchard_change_drop(orchard_change *c)
{
    __atomic_store_n(&c->busy,0,__ATOMIC_RELEASE);
}

static inline void orchard_change_cancel(orchard_change *c,orchard_publication *pub)
{
    if (c) __atomic_store_n(&c->phase,OrchardChangeCancelled,__ATOMIC_RELEASE);
    orchard_withdraw(pub);
}

static inline int orchard_change_move(orchard_change *c,t_u32 before,t_u32 after)
{
    return __atomic_compare_exchange_n(&c->phase,&before,after,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
}

static inline unsigned orchard_change_bytes(const orchard_sync_request *r)
{
    if (!r || !r->count || orchard_sync_size(r->key)!=r->count) return 0;
    return r->key==OrchardSyncSequence ? (unsigned)OrchardActiveSequenceBytes : r->count;
}

static inline int orchard_change_live(const orchard_change *c,const orchard_peer_registration *r,
                                       t_u64 now)
{
    return r && orchard_registration_same(&c->registration,r) &&
        c->registration.sampled_ns==r->sampled_ns && now>=r->sampled_ns &&
        now>=c->last_ns && now<=c->until_ns;
}

/* A copied, independently bounded request. Never retain an IOCTL pointer,
 * unused channel records or uninitialized caller padding. A ticket means
 * queued only. The original operation must later confirm its own ticket. */
static inline int orchard_change_offer(orchard_change *c,orchard_publication *pub,
        const orchard_peer_registration *r,const orchard_sync_request *input,
        t_u64 now,uint64_t *ticket)
{
    unsigned bytes=c && input!=&c->request ? orchard_change_bytes(input) : 0;
    if (!pub || !ticket || *ticket || !bytes || !orchard_change_take(c)) {
        orchard_change_cancel(c,pub);
        return 0;
    }
    int ok=c->ticket!=~(t_u64)0 && orchard_change_live(c,r,now) &&
        orchard_change_move(c,OrchardChangeIdle,OrchardChangeQueued);
    orchard_withdraw(pub);
    if (ok) {
        c->last_ns=now;
        __builtin_memset(&c->request,0,sizeof(c->request));
        c->request.key=input->key;
        c->request.count=input->count;
        __builtin_memcpy(c->request.bytes,input->bytes,bytes);
        const t_u64 issued=__atomic_add_fetch(&c->ticket,1,__ATOMIC_RELEASE);
        ok=__atomic_load_n(&c->phase,__ATOMIC_ACQUIRE)==OrchardChangeQueued;
        if (ok) *ticket=issued;
    }
    if (!ok) orchard_change_cancel(c,pub);
    orchard_change_drop(c);
    return ok;
}

/* Readiness never consumes the ticket. A stale query must not cancel a
 * different change. The final check must repeat all lifetime checks. */
static inline enum orchard_change_progress orchard_change_status(orchard_change *c,
        const orchard_peer_registration *r,t_u64 now,uint64_t ticket)
{
    if (!c || !r || !ticket) return OrchardChangeInvalid;
    /* Serialized gate: do not compete with the one scheduled worker
     * while the request is queued. Pending is never an acknowledgement. */
    if (__atomic_load_n(&c->phase,__ATOMIC_ACQUIRE)==OrchardChangeQueued)
        return __atomic_load_n(&c->ticket,__ATOMIC_ACQUIRE)==ticket &&
            now>=r->sampled_ns && now<=__atomic_load_n(&c->until_ns,__ATOMIC_ACQUIRE) ?
            OrchardChangePending : OrchardChangeInvalid;
    if (!orchard_change_take(c)) return OrchardChangePending;
    enum orchard_change_progress status=OrchardChangeInvalid;
    if (ticket==c->ticket && orchard_change_live(c,r,now)) {
        const t_u32 phase=__atomic_load_n(&c->phase,__ATOMIC_ACQUIRE);
        if (phase==OrchardChangeQueued) status=OrchardChangePending;
        if (phase==OrchardChangeApplied) status=OrchardChangeCanConfirm;
    }
    orchard_change_drop(c);
    return status;
}

static inline int orchard_change_confirm(orchard_change *c,orchard_publication *pub,
        const orchard_peer_registration *r,const orchard_sync_request *input,
        t_u64 now,uint64_t ticket)
{
    unsigned bytes=c && input!=&c->request ? orchard_change_bytes(input) : 0;
    if (!pub || !ticket || !bytes || !orchard_change_take(c)) {
        orchard_change_cancel(c,pub);
        return 0;
    }
    const int ok=c->ticket==ticket && orchard_change_live(c,r,now) &&
        input->key==c->request.key && input->count==c->request.count &&
        !__builtin_memcmp(input->bytes,c->request.bytes,bytes) &&
        orchard_change_move(c,OrchardChangeApplied,OrchardChangeIdle);
    if (ok) {
        c->last_ns=now;
        __builtin_memset(&c->request,0,sizeof(c->request));
    } else orchard_change_cancel(c,pub);
    orchard_change_drop(c);
    return ok;
}
