// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerTimeline.h"

/* A successful read describes an installed, currently usable home-channel
 * agreement. It is not an echo of a SET buffer and must not activate one.
 * Serialize this with policy updates, queue handling and power transitions.
 * The output is a private record supplied by the owner, not IOCTL storage. */
static inline int orchard_aw_answer_at(mlan_adapter *a,const orchard_peer_binding *peer,
                                       t_u64 policy,t_u64 revision,enum orchard_sync_key key,
                                       orchard_sync_request *out,t_u64 *sampled)
{
    if (!out || !sampled) return 0;
    __builtin_memset(out,0,sizeof(*out));
    const unsigned count=orchard_sync_size(key);
    orchard_home_slot slot;
    t_u64 now=0;
    if (!a || !count || !policy || policy!=orchard_aw_policy(a,peer) ||
        !orchard_aw_slot(a,revision,peer,&slot) ||
        !orchard_home_current(a,peer,&slot,*sampled,&now) ||
        revision!=a->orchard_aw.local.revision || policy!=a->orchard_aw.policy) return 0;
    const orchard_aw_state *s=&a->orchard_aw;
    const orchard_aw_control *c=&s->control;
    t_u8 *p=out->bytes;
    p[0]=1;
    switch (key) {
    case OrchardSyncEnable:
        p[8]=1;
        break;
    case OrchardSyncParams:
        p[4]=p[8]=p[12]=16;
        p[16]=(t_u8)c->period;
        p[17]=(t_u8)(c->period>>8);
        break;
    case OrchardSyncState:
        p[4]=1;
        __builtin_memcpy(p+8,c->master,6);
        p[16]=c->mode;
        break;
    case OrchardSyncPresence:
        p[4]=4;
        break;
    case OrchardSyncChannel:
        p[4]=c->channel;
        break;
    case OrchardSyncSequence:
        __builtin_memcpy(p,s->request,OrchardActiveSequenceBytes);
        break;
    default:
        return 0;
    }
    if (!orchard_aw_slot(a,revision,peer,&slot) ||
        !orchard_home_current(a,peer,&slot,now,&now) ||
        !orchard_aw_slot(a,revision,peer,&slot) || policy!=s->local.policy ||
        policy!=orchard_aw_policy(a,peer)) {
        __builtin_memset(out,0,sizeof(*out));
        return 0;
    }
    out->key=key;
    out->count=count;
    *sampled=now;
    return 1;
}

static inline int orchard_aw_answer(mlan_adapter *a,const orchard_peer_binding *peer,
                                    t_u64 policy,t_u64 revision,enum orchard_sync_key key,
                                    orchard_sync_request *out)
{
    t_u64 now=0;
    return orchard_aw_answer_at(a,peer,policy,revision,key,out,&now);
}
