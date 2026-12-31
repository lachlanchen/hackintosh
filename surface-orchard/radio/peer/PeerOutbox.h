// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerTarget.h"
#if !defined(ORCHARD_HOST_MAILBOX) || !defined(ORCHARD_PEER_CORE)
#error "Isolated paired worker only"
#endif
#include "PeerPublication.h"
#include "PeerSizes.h"
#if defined(ORCHARD_TX_OVERLAP) && !defined(ORCHARD_TX_RECEIPT)
#error "Overlapping copies require a posted TX receipt"
#endif

/* One ordinary outbound Ethernet frame, never an mbuf or a caller pointer.
 * The port and worker never wait for one another. The owner keeping the
 * probe alive must also drain both sides before releasing its storage. */
enum { OrchardOutEmpty, OrchardOutWriting, OrchardOutReady, OrchardOutReading, OrchardOutClosed };
typedef struct {
    orchard_peer_registration registration;
    uint64_t serial,policy,revision,observed_ns,until_ns,last_ns;
    unsigned count;
    uint8_t bytes[OrchardInMax]; // shared storage, outbound admission still uses OrchardOutMax
#ifdef ORCHARD_PEER_TX_YIELD
    uint16_t after_tx; /* expected consumer plus one, including ring rollover */
#ifdef ORCHARD_PEER_PASS
    uint8_t followed, remote[6], master[6];
    uint64_t start_ns, end_ns, budget_ns;
#endif
#endif
} orchard_peer_frame_copy;

typedef struct {
    uint32_t state;
    orchard_peer_frame_copy frame;
#ifdef ORCHARD_PEER_BURST
    // The following packet shares the first packet's agreement and deadline.
    // It cannot be appended again after either packet has yielded.
    struct {
        unsigned count;
        uint8_t bytes[OrchardOutMax];
    } next;
    uintptr_t posting; /* equality cookie only, never dereferenced */
    uint16_t producer, sequence;
    uint8_t mapped;
#ifdef ORCHARD_TX_RECEIPT
    uint64_t pair_id;
    uint8_t deferred;
#ifdef ORCHARD_TX_OVERLAP
    uint8_t awaiting;
#endif
    // Producer-private scratch, not a queue slot. The worker and close
    // paths never clear this storage while mbuf_copydata owns it.
    uint32_t copying;
    uint8_t scratch[OrchardOutMax];
#endif
#endif
} orchard_outbox;

static inline int orchard_out_move(orchard_outbox *q,uint32_t before,uint32_t after)
{
    return q && __atomic_compare_exchange_n(&q->state,&before,after,0,
                                            __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
}

/* Only the current producer or consumer may call this, exactly once.
 * Concurrent shutdown wins over returning an empty slot to the producer. */
static inline void orchard_out_clear(orchard_outbox *q)
{
    __builtin_memset(&q->frame,0,sizeof(q->frame));
#ifdef ORCHARD_PEER_BURST
    __builtin_memset(&q->next,0,sizeof(q->next));
    q->posting=0;
    q->mapped=0;
    q->producer=q->sequence=0;
#ifdef ORCHARD_TX_RECEIPT
    q->pair_id=0;
    q->deferred=0;
#ifdef ORCHARD_TX_OVERLAP
    q->awaiting=0;
#endif
#endif
#endif
}

static inline void orchard_out_drop(orchard_outbox *q,uint32_t phase)
{
    orchard_out_clear(q);
    orchard_out_move(q,phase,OrchardOutEmpty);
}

static inline void orchard_out_close(orchard_outbox *q)
{
    if (q && __atomic_exchange_n(&q->state,OrchardOutClosed,__ATOMIC_ACQ_REL)==OrchardOutReady)
        orchard_out_clear(q);
}

#ifdef ORCHARD_TX_RECEIPT_TURNS
enum { OrchardTxAdmission=2 };
#endif

/* Check the exact published agreement, not just addresses or a nominal
 * channel. No reader can authorize an earlier serial. */
static inline int orchard_frame_current(orchard_peer_frame_copy *f,orchard_publication *p,
                                        const orchard_peer_registration *r,uint64_t now,int begin)
{
    if (!f || !r || !orchard_reply_take(p)) return 0;
    int ok=__atomic_load_n(&p->state,__ATOMIC_ACQUIRE)==OrchardReplyReady &&
        p->serial && p->policy && p->revision && p->observed_ns>=r->sampled_ns &&
        orchard_registration_same(r,&p->registration) && r->sampled_ns==p->registration.sampled_ns;
#ifdef ORCHARD_TX_RECEIPT_TURNS
    // The producer timestamps before taking this gate. A new publication
    // may have overtaken it. Reject only that unbound packet, never a
    // commit, delivery or worker check. Do not advance any clock.
    if (ok && begin==OrchardTxAdmission && !f->serial && now &&
        now>=r->sampled_ns && now<p->observed_ns &&
        p->observed_ns<=p->last_ns && p->last_ns<=p->until_ns) ok=0;
#endif
    if (ok && (!now || now<p->observed_ns || now<p->last_ns || now>p->until_ns)) {
        if (now>p->last_ns) p->last_ns=now;
        orchard_withdraw(p);
        ok=0;
    }
    if (ok && begin && !f->serial) {
        f->registration=*r;
        f->serial=p->serial;
        f->revision=p->revision;
        f->policy=p->policy;
        f->observed_ns=p->observed_ns;
        f->until_ns=p->until_ns;
    }
    ok=ok && f->serial==p->serial && f->policy==p->policy && f->revision==p->revision &&
        f->observed_ns==p->observed_ns && f->until_ns==p->until_ns && now>=f->last_ns &&
        orchard_registration_same(r,&f->registration) && r->sampled_ns==f->registration.sampled_ns &&
        __atomic_load_n(&p->state,__ATOMIC_ACQUIRE)==OrchardReplyReady;
    if (ok) p->last_ns=f->last_ns=now;
    orchard_reply_drop(p);
    return ok;
}

static inline int orchard_out_current(orchard_outbox *q,uint32_t phase,orchard_publication *p,
                                      const orchard_peer_registration *r,uint64_t now)
{
    return q && __atomic_load_n(&q->state,__ATOMIC_ACQUIRE)==phase &&
#ifdef ORCHARD_TX_RECEIPT_TURNS
        orchard_frame_current(&q->frame,p,r,now,phase==OrchardOutWriting ? OrchardTxAdmission : 0) &&
#else
        orchard_frame_current(&q->frame,p,r,now,phase==OrchardOutWriting) &&
#endif
        __atomic_load_n(&q->state,__ATOMIC_ACQUIRE)==phase;
}

static inline uint8_t *orchard_out_begin(orchard_outbox *q,orchard_publication *p,
                                          const orchard_peer_registration *r,uint64_t now,unsigned count)
{
    if (count<OrchardOutMin || count>OrchardOutMax ||
        !orchard_out_move(q,OrchardOutEmpty,OrchardOutWriting)) return 0;
    if (!orchard_out_current(q,OrchardOutWriting,p,r,now)) {
        orchard_out_drop(q,OrchardOutWriting);
        return 0;
    }
    q->frame.count=count;
    return q->frame.bytes;
}

/* Call after every successful begin, with copied=false on any error. */
static inline int orchard_out_commit(orchard_outbox *q,orchard_publication *p,
                                      const orchard_peer_registration *r,uint64_t now,int copied)
{
    const uint8_t *b=q->frame.bytes;
    if (copied && r && b[12]==0x86 && b[13]==0xdd &&
        !__builtin_memcmp(b+6,r->local[1],6) && orchard_out_current(q,OrchardOutWriting,p,r,now) &&
        orchard_out_move(q,OrchardOutWriting,OrchardOutReady)) return 1;
    orchard_out_drop(q,OrchardOutWriting);
    return 0;
}

#ifdef ORCHARD_PEER_BURST
enum { OrchardOutAppending=OrchardOutClosed+1 };
#ifdef ORCHARD_TX_OVERLAP
enum { OrchardCopyIdle, OrchardCopyOwner, OrchardCopyOpen, OrchardCopyHeld };
#endif

static inline int orchard_append_release(orchard_outbox *q)
{
    if (orchard_out_move(q,OrchardOutAppending,OrchardOutReady)) return 1;
    orchard_out_drop(q,OrchardOutAppending); /* concurrent shutdown */
    return 0;
}

#ifdef ORCHARD_TX_OVERLAP
// Only the producer that was inside mbuf_copydata when the worker
// submitted the first frame may finish that same pair. A holder is a
// receipt, not another deliverable first frame.
static __attribute__((noinline,unused)) int orchard_finish_overlap(orchard_outbox *q,
        orchard_publication *p,const orchard_peer_registration *r,uint64_t now,unsigned n,int copied)
{
    if (!q || __atomic_load_n(&q->copying,__ATOMIC_ACQUIRE)!=OrchardCopyHeld ||
        !orchard_out_move(q,OrchardOutReady,OrchardOutAppending)) return 0;
    orchard_peer_frame_copy *f=&q->frame;
    const uint8_t *b=q->scratch;
    const int accept=copied && r && q->awaiting && q->pair_id && q->mapped==1 &&
        !q->posting && !q->next.count && !q->deferred && f->after_tx && f->followed==1 &&
        n>=OrchardOutMin && n<=OrchardOutMax && b[12]==0x86 && b[13]==0xdd &&
        !__builtin_memcmp(b+6,r->local[1],6) &&
        (n!=f->count || __builtin_memcmp(f->bytes,b,n)) &&
        orchard_out_current(q,OrchardOutAppending,p,r,now);
    if (!accept) {
        orchard_out_drop(q,OrchardOutAppending);
        return 0;
    }
    __builtin_memset(f->bytes,0,sizeof(f->bytes));
    __builtin_memcpy(f->bytes,b,n);
    f->count=n;
    q->awaiting=0;
    return orchard_append_release(q);
}
#endif

static inline uint8_t *orchard_append_begin(orchard_outbox *q,orchard_publication *p,
        const orchard_peer_registration *r,uint64_t now,unsigned n)
{
    if (n<OrchardOutMin || n>OrchardOutMax ||
        !orchard_out_move(q,OrchardOutReady,OrchardOutAppending)) return 0;
    if (q->next.count || q->posting || q->frame.after_tx || q->frame.followed ||
        !orchard_out_current(q,OrchardOutAppending,p,r,now)) {
        orchard_append_release(q);
        return 0;
    }
    q->next.count=n;
    return q->next.bytes;
}

// A failed second copy must not destroy the valid first packet.
static __attribute__((noinline,unused)) int orchard_append_commit(orchard_outbox *q,orchard_publication *p,
        const orchard_peer_registration *r,uint64_t now,int copied)
{
    const uint8_t *b=q->next.bytes;
    const unsigned n=q->next.count;
    const int accept=copied && r && n>=OrchardOutMin && n<=OrchardOutMax &&
        b[12]==0x86 && b[13]==0xdd && !__builtin_memcmp(b+6,r->local[1],6) &&
        (n!=q->frame.count || __builtin_memcmp(q->frame.bytes,b,n)) &&
        orchard_out_current(q,OrchardOutAppending,p,r,now);
    if (!accept) __builtin_memset(&q->next,0,sizeof(q->next));
    return orchard_append_release(q) && accept;
}
#endif
