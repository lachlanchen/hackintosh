// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerIdentity.h"

/* The host publishes one nonmoving probe under the station connection
 * lock. Readers acquire it only on the serialized MLAN main path. The
 * pointer stays installed until that adapter and all workers are gone. */
static inline int orchard_worker_arm(orchard_probe *p,mlan_adapter *a,t_ptr token)
{
    t_u32 unused=0;
    if (!p || p->box.owner!=&p->reads || !a || !token || token>(t_ptr)-3 ||
        __atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE) ||
        !__atomic_compare_exchange_n(&p->armed,&unused,1,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))
        return 0;
    orchard_stamp(a,p->generation);
    p->link=orchard_association(a);
    p->token=token;
    void *empty=MNULL;
    if (!(p->generation[0]&1) || !(p->generation[1]&1) || !orchard_same_association(a,p->link) ||
        !orchard_clock_now(a,&p->requested_ns) ||
        __atomic_load_n(&p->box.cancelled,__ATOMIC_ACQUIRE) ||
        !__atomic_compare_exchange_n(&a->orchard_probe_slot,&empty,p,0,__ATOMIC_RELEASE,__ATOMIC_RELAXED)) {
        orchard_mailbox_cancel(&p->box);
        return 0;
    }
    return 1;
}

/* A queued request can be older than the first GET. Bound the entire
 * observation and recheck ownership after draining the final command. */
static inline int orchard_worker_confirm(const orchard_probe *p,mlan_adapter *a,t_u64 sampled)
{
    t_u64 end=0;
    return p && a && p->retired && p->reads.issued==3 && p->reads.completed==3 &&
        p->reads.token==p->token && p->reads.association==p->link &&
        p->reads.epoch[0]==p->generation[0] && p->reads.epoch[1]==p->generation[1] &&
        p->requested_ns<=p->reads.start_ns && p->reads.start_ns<=sampled &&
        __atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE)==p &&
        orchard_identity_current(&p->reads,a) && orchard_commands_drained(a,MTRUE) &&
        orchard_clock_now(a,&end) && end>=sampled && end-p->requested_ns<100000000 &&
        !__atomic_load_n(&p->box.active,__ATOMIC_ACQUIRE) &&
        !__atomic_load_n(&p->box.cancelled,__ATOMIC_ACQUIRE);
}

/* The host may only read immutable fields after publication. It cannot
 * dereference the adapter here: the observation is not a radio lease. */
static inline unsigned orchard_worker_history(const orchard_probe *p,const void *adapter,t_ptr token)
{
    if (!p) return ORCHARD_UNOBSERVED;
    const t_u32 status=__atomic_load_n(&p->observation,__ATOMIC_ACQUIRE);
    if (status==ORCHARD_UNOBSERVED) return status;
    if (status!=ORCHARD_MATCHED || !adapter || !token || token!=p->token ||
        p->reads.owner!=adapter || p->box.owner!=&p->reads ||
        __atomic_load_n(&p->box.cancelled,__ATOMIC_ACQUIRE)) return ORCHARD_REJECTED;
    return ORCHARD_MATCHED;
}

/* Still holding the main processing token but no spin lock. Only a new
 * pending command warrants another dispatch. WAIT must not spin the loop. */
static inline int orchard_worker_step(mlan_adapter *a)
{
    if (!a || a->mlan_processing!=MTRUE || a->hw_status!=WlanHardwareStatusReady)
        return 0;
    orchard_probe *p=__atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE);
    if (!p || p->retired || !orchard_commands_drained(a,MTRUE)) return 0;
    t_u64 now=0;
    if (!orchard_same_association(a,p->link) ||
        orchard_epoch(a,0)!=p->generation[0] || orchard_epoch(a,1)!=p->generation[1] ||
        !orchard_clock_now(a,&now) || now<p->requested_ns || now-p->requested_ns>=100000000)
        orchard_mailbox_cancel(&p->box);
    enum orchard_pair_state state=orchard_probe_drain(p,a,p->token,MTRUE);
    if (state==ORCHARD_PAIR_SUBMITTED) return 1;
    if (state==ORCHARD_PAIR_WAIT) return 0;
    /* Historical observation only. Never unlock data, select a channel,
     * change an address or advertise an AWDL interface from this result. */
    int ok=state==ORCHARD_PAIR_READY && orchard_worker_confirm(p,a,now);
    __atomic_store_n(&p->observation,ok ? ORCHARD_MATCHED : ORCHARD_REJECTED,__ATOMIC_RELEASE);
    return 0;
}
