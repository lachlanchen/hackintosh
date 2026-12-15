// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerRegistration.h"
#include "PeerRequest.h"

/* One publisher on the MLAN worker, one reader on the Wi-Fi gate. No
 * lock waiting, adapter references or IOCTL storage on the reading side.
 * Both the probe and this record stay pinned until both queues drain. */
enum { OrchardReplyEmpty, OrchardReplyBuilding, OrchardReplyReady };
enum { OrchardReplyBytes=12+24+24+8+8+OrchardSequenceBytes };
typedef struct {
    uint32_t busy,state;
    uint64_t serial,policy,revision,observed_ns,last_ns,until_ns;
    orchard_peer_registration registration;
    uint8_t bytes[OrchardReplyBytes];
} orchard_publication;

static inline void orchard_withdraw(orchard_publication *p)
{
    if (p) __atomic_store_n(&p->state,OrchardReplyEmpty,__ATOMIC_RELEASE);
}

/* Never spin: the other queue can be blocked on an unrelated controller
 * operation. A superseding writer always withdraws the previous snapshot. */
static inline int orchard_reply_take(orchard_publication *p)
{
    return p && !__atomic_exchange_n(&p->busy,1,__ATOMIC_ACQUIRE);
}

static inline void orchard_reply_drop(orchard_publication *p)
{
    __atomic_store_n(&p->busy,0,__ATOMIC_RELEASE);
}

static inline unsigned orchard_reply_offset(enum orchard_sync_key key)
{
    switch (key) {
    case OrchardSyncEnable: return 0;
    case OrchardSyncParams: return 12;
    case OrchardSyncState: return 36;
    case OrchardSyncPresence: return 60;
    case OrchardSyncChannel: return 68;
    case OrchardSyncSequence: return 76;
    default: return OrchardReplyBytes;
    }
}

/* First copy to an owner-private response, then confirm the same serial
 * after the last envelope callback. A caller cannot choose an offset.
 * A new publication, even for the same schedule, requires a new read. */
static inline int orchard_reply(orchard_publication *p,const orchard_peer_registration *r,
                                 enum orchard_sync_key key,uint64_t now,uint64_t *serial,
                                 orchard_sync_request *out)
{
    const unsigned n=orchard_sync_size(key),off=orchard_reply_offset(key);
    if (!r || !serial || (out ? *serial!=0 : *serial==0) || !n || n>OrchardReplyBytes-off ||
        !orchard_reply_take(p)) return 0;
    const uint64_t ticket=(p->serial<<6)|(unsigned)key;
    int ok=__atomic_load_n(&p->state,__ATOMIC_ACQUIRE)==OrchardReplyReady && p->serial &&
        p->revision && p->policy && (out || ticket==*serial) &&
        orchard_registration_same(r,&p->registration) && p->registration.sampled_ns==r->sampled_ns;
    if (ok && (!now || now<p->observed_ns || now<p->last_ns || now>p->until_ns)) {
        if (now>p->last_ns) p->last_ns=now;
        orchard_withdraw(p);
        ok=0;
    }
    if (ok) {
        p->last_ns=now;
        if (out) {
            __builtin_memset(out,0,sizeof(*out));
            __builtin_memcpy(out->bytes,p->bytes+off,n);
            out->key=key;
            out->count=n;
        }
        ok=__atomic_load_n(&p->state,__ATOMIC_ACQUIRE)==OrchardReplyReady;
        if (ok) *serial=ticket;
        else if (out) __builtin_memset(out,0,sizeof(*out));
    }
    orchard_reply_drop(p);
    return ok;
}
