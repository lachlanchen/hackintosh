// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerRegistration.h"
#include "PeerLocalChannels.h"

#ifndef ORCHARD_PEER_INTENT
#error "Peer elections require a named peer and a real sync request"
#endif

// The IO80211 gate can name only the direct master of the two frames
// handed to it. This value is not itself a schedule or a capability.
typedef struct {
    uint64_t probe,confirmed_ns;
    uint8_t master[6];
} orchard_follow_source;

typedef struct {
    orchard_follow_source source;
    uint16_t period;
    uint8_t channel,mode;
    uint8_t slots[OrchardActiveSequenceBytes];
} orchard_follow_plan;

enum { OrchardFollowEmpty, OrchardFollowOffered, OrchardFollowCopying,
       OrchardFollowReady, OrchardFollowTaken, OrchardFollowClosed };

// Sticky evidence from this one registration. These bits are never an
// input to a policy decision or a claim about a currently usable window.
enum { OrchardSawMaster=1, OrchardSawPhase=2, OrchardSawChoice=4,
       OrchardSawControls=8, OrchardSawLocal=16, OrchardSawReply=32 };

typedef struct {
    uint32_t state,locked,resumes,history;
    int (*resume)(void *,uintptr_t,unsigned,uint64_t,uint64_t);
    uint64_t start_ns,ordinal;
    orchard_follow_source source;
    orchard_follow_plan plan;
} orchard_follower;

static inline void orchard_follow_note(orchard_follower *f,uint32_t bits)
{
    __atomic_fetch_or(&f->history,bits,__ATOMIC_RELEASE);
}

static inline int orchard_follow_live(const orchard_follow_source *s,
        const orchard_peer_registration *r,uint64_t now)
{
    static const uint8_t zero[6]={0};
    return s && orchard_registration_valid(r) && s->probe==r->probe &&
        s->confirmed_ns>=r->sampled_ns && now>=s->confirmed_ns &&
        now-s->confirmed_ns<16384000 && now-r->requested_ns<100000000 &&
        !(s->master[0]&1) && __builtin_memcmp(s->master,zero,6) &&
        __builtin_memcmp(s->master,r->bssid,6) && __builtin_memcmp(s->master,r->local[0],6) &&
        __builtin_memcmp(s->master,r->local[1],6);
}

static inline int orchard_follow_valid(const orchard_follower *f,
        const orchard_peer_registration *r,const orchard_follow_plan *v,uint64_t now)
{
    uint16_t mask=0;
    return f && v && orchard_follow_live(&f->source,r,now) &&
        v->source.probe==f->source.probe && v->source.confirmed_ns==f->source.confirmed_ns &&
        !__builtin_memcmp(v->source.master,f->source.master,6) &&
        v->period && v->mode && v->channel==r->channel &&
        orchard_local_active_mask(v->slots,sizeof(v->slots),v->channel,&mask);
}

static inline int orchard_follow_advance(orchard_follower *f,uint32_t before,uint32_t after)
{
    return __atomic_compare_exchange_n(&f->state,&before,after,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
}

static inline uint32_t orchard_follow_stop(orchard_follower *f)
{
    return __atomic_exchange_n(&f->state,OrchardFollowClosed,__ATOMIC_ACQ_REL);
}

// One gate writer. The MLAN consumer can acquire this copy once, and
// must revalidate it against its own observations. Never recycle it.
static inline int orchard_follow_offer(orchard_follower *f,
        const orchard_peer_registration *r,const orchard_follow_plan *v,uint64_t now)
{
    if (!f || __atomic_load_n(&f->state,__ATOMIC_ACQUIRE)!=OrchardFollowOffered ||
        v==&f->plan || !orchard_follow_valid(f,r,v,now) ||
        !orchard_follow_advance(f,OrchardFollowOffered,OrchardFollowCopying)) return 0;
    f->plan=*v;
    if (!orchard_follow_advance(f,OrchardFollowCopying,OrchardFollowReady)) return 0;
    orchard_follow_note(f,OrchardSawChoice);
    return 1;
}
