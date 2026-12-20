// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#ifdef ORCHARD_VISIT_REHEARSAL
#include "PeerVisitWire.h"
#endif
#ifdef ORCHARD_CHANNEL_MAP
#include "StationClock.h"
#endif

/* Lifetime of the adapter, through final drain. Each device instance can
 * request one observation. No channel or policy value comes from userland. */
enum { ORCHARD_POLICY_UNKNOWN, ORCHARD_POLICY_OFF, ORCHARD_POLICY_ON };
enum {
    ORCHARD_POLICY_IDLE, ORCHARD_POLICY_REQUESTED, ORCHARD_POLICY_PENDING,
    ORCHARD_POLICY_RETURNED, ORCHARD_POLICY_REFUSED, ORCHARD_POLICY_DISABLED,
    ORCHARD_POLICY_ENABLED
};

#ifdef ORCHARD_PEER_POLICY
int orchard_host_policy_arm(void *,t_u64);
int orchard_host_policy_return(void *,const mlan_ioctl_req *,mlan_status);
t_u32 orchard_host_policy_phase(const void *);
#ifdef ORCHARD_CHANNEL_MAP
t_u32 orchard_host_map_history(const void *);
t_u64 orchard_host_map_receipts(const void *);
int orchard_host_sample_arm(void *,t_u64);
t_u64 orchard_host_sample_result(const void *);
#endif
#endif

typedef struct {
    struct _mlan_adapter *owner;
    t_u64 epoch[2], association, requested_at;
    t_ptr token;
    t_u32 phase, witness, channel;
#ifdef ORCHARD_VISIT_REHEARSAL
    orchard_visit_wire visit;
#endif
#ifdef ORCHARD_CHANNEL_MAP
    t_u32 map_history;
    t_u64 sample_start,receipts;
    t_u32 measure;
    orchard_tsf_trial sample;
    t_u64 witnessed[2], clock_report;
#endif
    t_u8 ap[MLAN_MAC_ADDR_LENGTH], ports[2][MLAN_MAC_ADDR_LENGTH];
    mlan_ioctl_req request;
    mlan_ds_misc_cfg data;
} orchard_policy_query;

static inline t_u32 orchard_policy_phase(const orchard_policy_query *q)
{
    return __atomic_load_n(&q->phase,__ATOMIC_ACQUIRE);
}

static inline int orchard_policy_request_once(orchard_policy_query *q,t_u64 stamp,unsigned measure)
{
    t_u64 idle=0;
    if (!q || !stamp || !__atomic_compare_exchange_n(&q->requested_at,&idle,stamp,0,
                                                      __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))
        return 0;
#ifdef ORCHARD_CHANNEL_MAP
    q->measure=measure;
#else
    (void)measure;
#endif
    __atomic_store_n(&q->phase,ORCHARD_POLICY_REQUESTED,__ATOMIC_RELEASE);
    return 1;
}

static inline int orchard_policy_arm(orchard_policy_query *q,t_u64 stamp)
{
    return orchard_policy_request_once(q,stamp,0);
}

/* The completion path can run under the command lock. Never inspect
 * mutable driver state or post registry properties from this callback. */
static inline int orchard_policy_complete(orchard_policy_query *q,const mlan_ioctl_req *r,mlan_status status)
{
    if (!q || r!=&q->request) return 0;
    t_u32 pending=ORCHARD_POLICY_PENDING;
    const t_u32 next=status==MLAN_STATUS_SUCCESS ? ORCHARD_POLICY_RETURNED : ORCHARD_POLICY_REFUSED;
    __atomic_compare_exchange_n(&q->phase,&pending,next,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
    return 1;
}
