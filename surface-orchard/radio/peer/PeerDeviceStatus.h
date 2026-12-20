// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerTarget.h"
#include "PeerSecondaryHost.h"
#ifdef ORCHARD_PEER_STANDBY
#include "PeerStandby.h"
int orchard_read_standby(const orchard_secondary *,const void *,const void *,orchard_peer_standby *);
#endif
#if !defined(ORCHARD_PEER_CORE) || !defined(ORCHARD_HOST_MAILBOX)
#error "Missing paired role owner"
#endif

/* The verified publication makes the startup result immutable. Never
 * publish a local address, even for diagnostic purposes. */
static inline unsigned orchard_peer_startup(const orchard_secondary *op,const void *adapter,
                                             const t_u8 *station)
{
    if (!op || !adapter || __atomic_load_n(&op->verified,__ATOMIC_ACQUIRE)!=1 ||
        __atomic_load_n(&op->cancelled,__ATOMIC_ACQUIRE) || op->owner!=adapter ||
        !op->finished || !op->notified || op->failed || op->shared>1 ||
        op->issued!=(op->shared ? 5u : 3u) || op->completed!=op->issued ||
        op->shared!=!__builtin_memcmp(op->original[0],op->original[1],6) ||
        !__builtin_memcmp(op->original[0],op->local,6) ||
        (station && __builtin_memcmp(op->original[0],station,6))) return 0;
    return op->shared ? 2u : 1u;
}
