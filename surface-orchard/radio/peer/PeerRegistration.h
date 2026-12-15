// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdint.h>

/* Copied out of the serialized MLAN worker. Use fresh observations on
 * both sides of registration. This record is never an airtime grant. */
typedef struct {
    uint64_t epoch[2],association,probe,requested_ns,sampled_ns;
    uintptr_t adapter;
    uint8_t local[2][6],bssid[6],channel;
} orchard_peer_registration;

static inline int orchard_registration_valid(const orchard_peer_registration *r)
{
    static const uint8_t zero[6]={0};
    return r && r->adapter && r->probe && r->requested_ns && r->sampled_ns>=r->requested_ns &&
        r->sampled_ns-r->requested_ns<100000000 && r->association && r->association!=~(uint64_t)0 &&
        (r->epoch[0]&1) && (r->epoch[1]&1) && r->epoch[0]!=~(uint64_t)0 &&
        r->epoch[1]!=~(uint64_t)0 && r->channel && r->channel<=165 &&
        !((r->local[0][0]|r->local[1][0]|r->bssid[0])&1) &&
        __builtin_memcmp(r->local[0],zero,6) && __builtin_memcmp(r->local[1],zero,6) &&
        __builtin_memcmp(r->bssid,zero,6) && __builtin_memcmp(r->local[0],r->local[1],6) &&
        __builtin_memcmp(r->local[0],r->bssid,6) && __builtin_memcmp(r->local[1],r->bssid,6);
}

static inline int orchard_registration_link(const orchard_peer_registration *a,
                                             const orchard_peer_registration *b)
{
    return orchard_registration_valid(a) && orchard_registration_valid(b) &&
        a->adapter==b->adapter && a->association==b->association &&
        a->epoch[0]==b->epoch[0] && a->epoch[1]==b->epoch[1] && a->channel==b->channel &&
        !__builtin_memcmp(a->local,b->local,sizeof(a->local)) &&
        !__builtin_memcmp(a->bssid,b->bssid,6);
}

static inline int orchard_registration_same(const orchard_peer_registration *a,
                                             const orchard_peer_registration *b)
{
    return orchard_registration_link(a,b) && a->probe==b->probe &&
        a->requested_ns==b->requested_ns && a->sampled_ns<=b->sampled_ns;
}

static inline int orchard_registration_renewed(const orchard_peer_registration *a,
                                                const orchard_peer_registration *b,uint64_t bound_ns)
{
    return orchard_registration_link(a,b) && a->probe<=UINTPTR_MAX-6 &&
        b->probe==a->probe+3 && a->sampled_ns<=bound_ns && bound_ns<=b->requested_ns;
}
