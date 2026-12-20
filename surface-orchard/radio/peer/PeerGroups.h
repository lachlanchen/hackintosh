// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerTarget.h"
#ifndef ORCHARD_PEER_CORE
#error "Peer group ownership does not apply to the station"
#endif
#include <stdint.h>

// One complete snapshot of link-layer IPv6 groups, never a sequence of
// deltas. Sorting makes two observations comparable even after list churn.
enum { OrchardGroupLimit=32, OrchardMemberLimit=256 };
typedef struct {
    uint32_t count;
    uint8_t mac[OrchardGroupLimit][6];
} orchard_groups;

static inline int orchard_group_record(orchard_groups *s,const uint8_t *mac)
{
    if (!s || s->count>OrchardGroupLimit || !mac || !(mac[0]&1)) return 0;
    // Ignore other multicast protocols. Never widen the BSS filter.
    if (mac[0]!=0x33 || mac[1]!=0x33) return 1;
    unsigned pos=0;
    for (;pos<s->count;++pos) {
        const int cmp=__builtin_memcmp(s->mac[pos],mac,6);
        if (!cmp) return 1;
        if (cmp>0) break;
    }
    if (s->count==OrchardGroupLimit) return 0;
    for (unsigned i=s->count;i>pos;--i) __builtin_memcpy(s->mac[i],s->mac[i-1],6);
    __builtin_memcpy(s->mac[pos],mac,6);
    ++s->count;
    return 1;
}

static inline int orchard_groups_valid(const orchard_groups *s)
{
    if (!s || s->count>OrchardGroupLimit) return 0;
    static const uint8_t zero[6]={0};
    for (unsigned i=0;i<OrchardGroupLimit;++i) {
        const uint8_t *v=s->mac[i];
        if (i>=s->count) {
            if (__builtin_memcmp(v,zero,6)) return 0;
        } else if (v[0]!=0x33 || v[1]!=0x33 ||
                   (i && __builtin_memcmp(s->mac[i-1],v,6)>=0)) return 0;
    }
    return 1;
}

typedef struct {
    uint64_t revision;
    orchard_groups entries;
} orchard_group_snapshot;

typedef struct {
    uint32_t busy;
    uint64_t latest;
    orchard_group_snapshot desired; // exchanged under busy
    orchard_group_snapshot applied; // read/written by the MLAN worker only
} orchard_group_queue;

static inline int orchard_group_fresh(const orchard_group_queue *q,uint64_t rev)
{
    return q && rev && rev!=UINT64_MAX && __atomic_load_n(&q->latest,__ATOMIC_ACQUIRE)==rev;
}

// Invalidate first. An allocation error, a concurrent change or a closed
// port must never leave an old group eligible while a new list is pending.
static inline uint64_t orchard_group_next(uint64_t *serial)
{
    if (!serial) return 0;
    uint64_t before=__atomic_load_n(serial,__ATOMIC_ACQUIRE);
    while (before!=UINT64_MAX) {
        if (__atomic_compare_exchange_n(serial,&before,before+1,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))
            return before+1==UINT64_MAX ? 0 : before+1;
    }
    return 0;
}

static inline uint64_t orchard_group_notice(orchard_group_queue *q)
{
    return q ? orchard_group_next(&q->latest) : 0;
}

static inline void orchard_group_close(orchard_group_queue *q)
{
    if (q) __atomic_store_n(&q->latest,UINT64_MAX,__ATOMIC_RELEASE);
}

static inline int orchard_group_post(orchard_group_queue *q,uint64_t rev,const orchard_groups *s)
{
    if (!orchard_groups_valid(s) || !orchard_group_fresh(q,rev) ||
        __atomic_exchange_n(&q->busy,1,__ATOMIC_ACQ_REL)) return 0;
    int ok=orchard_group_fresh(q,rev) && q->desired.revision<rev;
    if (ok) {
        q->desired.entries=*s;
        q->desired.revision=rev;
        ok=orchard_group_fresh(q,rev);
    }
    __atomic_store_n(&q->busy,0,__ATOMIC_RELEASE);
    return ok;
}

// Skip intermediate snapshots. The caller must not take another one
// until the previous firmware request has drained.
static inline int orchard_group_take(orchard_group_queue *q,uint64_t after,orchard_group_snapshot *out)
{
    if (!q || !out || __atomic_exchange_n(&q->busy,1,__ATOMIC_ACQ_REL)) return 0;
    const int ok=q->desired.revision>after && orchard_group_fresh(q,q->desired.revision) &&
        orchard_groups_valid(&q->desired.entries);
    if (ok) *out=q->desired;
    __atomic_store_n(&q->busy,0,__ATOMIC_RELEASE);
    return ok && orchard_group_fresh(q,out->revision);
}

static inline int orchard_group_admits(const orchard_group_queue *q,const uint8_t *destination)
{
    if (!q || !destination || destination[0]!=0x33 || destination[1]!=0x33 ||
        !orchard_group_fresh(q,q->applied.revision) || q->applied.entries.count>OrchardGroupLimit)
        return 0;
    const orchard_groups *s=&q->applied.entries;
    for (unsigned i=0;i<s->count;++i)
        if (!__builtin_memcmp(s->mac[i],destination,6)) return orchard_group_fresh(q,q->applied.revision);
    return 0;
}
