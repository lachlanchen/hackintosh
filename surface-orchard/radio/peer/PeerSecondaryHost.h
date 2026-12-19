// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "RoleMode.h"

/* One fixed allocation in the controller, from adapter creation until all
 * workers have stopped and unregister has drained the last callback. */
typedef struct {
    struct _mlan_adapter *owner;
    void *host;
    t_u64 epoch[2], association, start;
    t_ptr token;
    t_u8 original[2][MLAN_MAC_ADDR_LENGTH], local[MLAN_MAC_ADDR_LENGTH];
    mlan_ioctl_req requests[5];
    mlan_ds_bss bodies[5];
    unsigned issued, completed, shared, failed, finished;
    t_u32 active, cancelled, armed, notified, verified, channel_hint;
    t_u64 armed_at;
    void (*notify)(void *,int);
} orchard_secondary;

int orchard_host_secondary_start(orchard_secondary *,void *,void (*)(void *,int));
int orchard_host_secondary_return(orchard_secondary *,void *,const mlan_ioctl_req *,mlan_status);

/* Linux mwifiex uses both a firmware flag and a separate driver enable.
 * This is the flag observation only, not a second-channel permission. */
enum { ORCHARD_BIT_UNKNOWN, ORCHARD_BIT_CLEAR, ORCHARD_BIT_SET };
static inline t_u32 orchard_channel_hint(const orchard_secondary *op,const void *adapter)
{
    if (!op || !adapter || __atomic_load_n(&op->verified,__ATOMIC_ACQUIRE)!=1 ||
        op->owner!=adapter || __atomic_load_n(&op->cancelled,__ATOMIC_ACQUIRE) ||
        op->channel_hint>ORCHARD_BIT_SET)
        return ORCHARD_BIT_UNKNOWN;
    return op->channel_hint;
}

static inline void orchard_secondary_cancel(orchard_secondary *op)
{
    __atomic_store_n(&op->cancelled,1,__ATOMIC_RELEASE);
}

#ifdef ORCHARD_ROLE_SURVEY
enum { ORCHARD_ROLE_WAIT, ORCHARD_ROLE_DISTINCT, ORCHARD_ROLE_SHARED, ORCHARD_ROLE_REJECTED };

/* These are historical boot observations, not permission to send traffic.
 * Use only while the caller holds a reference to the host. */
static inline t_u32 orchard_role_history(const orchard_secondary *op,const void *adapter)
{
    if (!op || !adapter || __atomic_load_n(&op->cancelled,__ATOMIC_ACQUIRE))
        return ORCHARD_ROLE_REJECTED;
    if (!__atomic_load_n(&op->verified,__ATOMIC_ACQUIRE)) return ORCHARD_ROLE_WAIT;
#ifdef ORCHARD_LOCAL_ROLE
    const unsigned count=op->shared ? 5u : 3u;
    if (!__builtin_memcmp(op->original[0],op->local,6) ||
        op->shared!=!__builtin_memcmp(op->original[0],op->original[1],6))
        return ORCHARD_ROLE_REJECTED;
#else
    const unsigned count=3;
#endif
    if (op->owner!=adapter || !op->finished || op->failed || op->issued!=count || op->completed!=count ||
        op->shared>1 || __atomic_load_n(&op->cancelled,__ATOMIC_ACQUIRE))
        return ORCHARD_ROLE_REJECTED;
    return op->shared ? ORCHARD_ROLE_SHARED : ORCHARD_ROLE_DISTINCT;
}
#endif
