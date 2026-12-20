// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerRegistration.h"

/* PCI radio and two firmware slots only. No association, channel, clock,
 * probe token or permission to exchange traffic. Never cast to a link. */
typedef struct {
    uintptr_t adapter;
    uint64_t epoch[2];
    uint8_t local[2][6];
} orchard_peer_standby;

static inline int orchard_standby_valid(const orchard_peer_standby *s)
{
    static const uint8_t zero[6]={0};
    if (!s || !s->adapter || !__builtin_memcmp(s->local[0],s->local[1],6)) return 0;
    for (unsigned i=0;i<2;++i)
        if (!(s->epoch[i]&1) || s->epoch[i]==UINT64_MAX || (s->local[i][0]&1) ||
            !__builtin_memcmp(s->local[i],zero,6)) return 0;
    return 1;
}

static inline int orchard_standby_same(const orchard_peer_standby *s,const orchard_peer_standby *other)
{
    return orchard_standby_valid(s) && orchard_standby_valid(other) && s->adapter==other->adapter &&
        s->epoch[0]==other->epoch[0] && s->epoch[1]==other->epoch[1] &&
        !__builtin_memcmp(s->local,other->local,sizeof(s->local));
}

static inline int orchard_standby_join(const orchard_peer_standby *s,const orchard_peer_registration *r)
{
    return orchard_standby_valid(s) && orchard_registration_valid(r) && s->adapter==r->adapter &&
        s->epoch[0]==r->epoch[0] && s->epoch[1]==r->epoch[1] &&
        !__builtin_memcmp(s->local,r->local,sizeof(s->local));
}
