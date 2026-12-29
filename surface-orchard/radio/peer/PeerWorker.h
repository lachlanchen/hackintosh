// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerIdentity.h"

/* First association only unless the isolated build witnessed a skipped
 * home, a full disconnect and a new join. Do not read station fields on the
 * host thread. The two port epochs and the association are atomic, and
 * the startup record is immutable after its release publication. */
static inline int orchard_worker_origin(const orchard_probe *p,const mlan_adapter *a)
{
    const orchard_secondary *s=p->startup;
    const orchard_probe *before=p->original;
    if (before && (before->original || before->startup!=s || before->link!=p->link ||
        __atomic_load_n(&before->box.cancelled,__ATOMIC_ACQUIRE))) return 0;
#ifdef ORCHARD_PEER_STATION
    if (before && __builtin_memcmp(before->station,p->station,6)) return 0;
#endif
    return s && __atomic_load_n(&a->orchard_secondary_owner,__ATOMIC_ACQUIRE)==s &&
        __atomic_load_n(&s->verified,__ATOMIC_ACQUIRE)==1 && s->owner==a &&
        s->host==a->pmoal_handle && s->finished && !s->failed && s->notified &&
        s->issued==(s->shared ? 5u : 3u) && s->completed==s->issued &&
        s->epoch[0]==p->generation[0] && s->epoch[1]==p->generation[1] &&
        s->association<~(t_u64)0-1 &&
        (s->association+1==p->link
#ifdef ORCHARD_PEER_JOIN
         || !orchard_join_reason(a,s->association,p->link,before ? before->token : p->token)
#endif
#ifdef ORCHARD_DEFER_HOME
         || orchard_home_resumed(a,s->association,p->link,before ? before->token : p->token)
#endif
        ) &&
        !__atomic_load_n(&s->cancelled,__ATOMIC_ACQUIRE);
}

/* Only on the serialized MLAN path. Check before each GET and after
 * the last return, even when the live cache agrees with all three GETs. */
static inline int orchard_worker_continuity(const orchard_probe *p,const mlan_adapter *a)
{
    if (!orchard_worker_origin(p,a) || !orchard_port(a,a->priv[1],1) ||
        !orchard_same_association(a,p->link) || !orchard_data_current(a,a->priv[1],p->generation))
        return 0;
    const orchard_secondary *s=p->startup;
#ifdef ORCHARD_PEER_STATION
    const t_u8 *station=p->station;
#else
    const t_u8 *station=s->original[0];
#endif
    return !__builtin_memcmp(station,a->priv[0]->curr_addr,6) &&
           !__builtin_memcmp(s->local,a->priv[1]->curr_addr,6);
}

/* The host publishes one nonmoving probe under the station connection
 * lock. Readers acquire it only on the serialized MLAN main path. The
 * pointer stays installed until that adapter and all workers are gone. */
#ifdef ORCHARD_PEER_STATION
static inline int orchard_worker_pin(orchard_probe *p,const t_u8 *confirmed)
{
    const t_u8 *factory=p->startup->original[0];
    const t_u8 *address=confirmed ? confirmed : factory;
    // Same policy as the station: restore the original, or use a local
    // unicast address. A firmware-confirmed peer must still be distinct.
    if (!orchard_valid_address(address) || (!(address[0]&2) && __builtin_memcmp(address,factory,6)) ||
        !__builtin_memcmp(address,p->startup->local,6)) return 0;
    __builtin_memcpy(p->station,address,6);
    return 1;
}

#ifdef ORCHARD_PEER_DEMAND
// On the station gate with the connection lock. A registered DOWN
// port may wait for its first typed request. Never park a renewal.
static inline int orchard_worker_first_stamp(orchard_probe *p,mlan_adapter *a)
{
    t_u64 stamp=0;
    if (!orchard_clock_now(a,&stamp) || !stamp || stamp==~(t_u64)0) return 0;
    const t_u64 named=__atomic_load_n(&p->family_ns,__ATOMIC_ACQUIRE);
    if (named==~(t_u64)0) {
        p->held_ns=stamp;
        __atomic_store_n(&p->held_token,p->token,__ATOMIC_RELEASE);
        return 1;
    }
    if (named>stamp) return 0;
    p->requested_ns=stamp;
    return 1;
}
#endif

static inline int orchard_worker_arm_station(orchard_probe *p,mlan_adapter *a,t_ptr token,const t_u8 *confirmed)
#else
static inline int orchard_worker_arm(orchard_probe *p,mlan_adapter *a,t_ptr token)
#endif
{
    t_u32 unused=0;
    if (!p || p->box.owner!=&p->reads || !a || !token || token>(t_ptr)-3 ||
        __atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE) ||
#ifdef ORCHARD_DEFER_HOME
        __atomic_load_n(&p->armed,__ATOMIC_ACQUIRE) ||
        __atomic_load_n(&p->box.cancelled,__ATOMIC_ACQUIRE) || orchard_home_defer(a,token) ||
#endif
        !__atomic_compare_exchange_n(&p->armed,&unused,1,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))
        return 0;
    orchard_stamp(a,p->generation);
    p->link=orchard_association(a);
    p->token=token;
    p->startup=__atomic_load_n(&a->orchard_secondary_owner,__ATOMIC_ACQUIRE);
    void *empty=MNULL;
    if (!(p->generation[0]&1) || !(p->generation[1]&1) || !orchard_same_association(a,p->link) ||
        !orchard_worker_origin(p,a) ||
#ifdef ORCHARD_PEER_STATION
        !orchard_worker_pin(p,confirmed) ||
#endif
#ifdef ORCHARD_PEER_DEMAND
        !orchard_worker_first_stamp(p,a) ||
#else
        !orchard_clock_now(a,&p->requested_ns) ||
#endif
        __atomic_load_n(&p->box.cancelled,__ATOMIC_ACQUIRE) ||
        !__atomic_compare_exchange_n(&a->orchard_probe_slot,&empty,p,0,__ATOMIC_RELEASE,__ATOMIC_RELAXED)) {
        orchard_mailbox_cancel(&p->box);
        return 0;
    }
    return 1;
}

#ifdef ORCHARD_PEER_STATION
static inline int orchard_worker_arm(orchard_probe *p,mlan_adapter *a,t_ptr token)
{
    return orchard_worker_arm_station(p,a,token,MNULL);
}
#endif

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
        orchard_worker_continuity(p,a) && orchard_identity_current(&p->reads,a) &&
        orchard_commands_drained(a,MTRUE) &&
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
        p->reads.owner!=adapter || p->box.owner!=&p->reads || !p->startup ||
        __atomic_load_n(&p->startup->cancelled,__ATOMIC_ACQUIRE) ||
        (p->original && __atomic_load_n(&p->original->box.cancelled,__ATOMIC_ACQUIRE)) ||
        __atomic_load_n(&p->box.cancelled,__ATOMIC_ACQUIRE)) return ORCHARD_REJECTED;
    return ORCHARD_MATCHED;
}

/* Only the main worker can follow the live station behind a completed
 * pair. The completed observations alone do not keep a radio lease. */
static inline int orchard_worker_pair(const orchard_probe *p,const mlan_adapter *a)
{
    return p && a && p->original && p->retired && p->original->retired &&
        __atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE)==p &&
        orchard_worker_history(p,a,p->token)==ORCHARD_MATCHED &&
        orchard_worker_history(p->original,a,p->original->token)==ORCHARD_MATCHED &&
        p->result.adapter==(uintptr_t)a && p->result.association==p->link &&
        p->result.epoch[0]==p->generation[0] && p->result.epoch[1]==p->generation[1] &&
        p->result.probe==p->token && p->original->result.probe==p->original->token &&
        orchard_registration_renewed(&p->original->result,&p->result,p->bound_ns) &&
        orchard_worker_continuity(p,a);
}

/* The host reads only a release-published value. The adapter is an
 * identity, not permission to read fields outside the main worker. */
static inline int orchard_worker_read(const orchard_probe *p,const void *adapter,t_ptr token,
                                       t_u64 now,orchard_peer_registration *out)
{
    if (!out || !p || out==&p->result || orchard_worker_history(p,adapter,token)!=ORCHARD_MATCHED ||
        (p->original && out==&p->original->result)) return 0;
    const orchard_peer_registration current=p->result;
    if (!orchard_registration_valid(&current) || current.probe!=token ||
        current.adapter!=(uintptr_t)adapter || now<current.sampled_ns ||
        now-current.requested_ns>=100000000 ||
        orchard_worker_history(p,adapter,token)!=ORCHARD_MATCHED) return 0;
    *out=current;
    return 1;
}

/* One replacement under the connection lock. Never recycle request
 * storage: late callbacks from the first triple keep their own mailbox. */
static inline int orchard_worker_renew(orchard_probe *p,const orchard_probe *first,
                                        mlan_adapter *a,t_ptr token,t_u64 bound_ns)
{
    t_u32 unused=0;
    if (!p || !first || !a || first==p || !token || token>(t_ptr)-6 ||
        p->box.owner!=&p->reads || __atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE)!=first ||
        orchard_worker_history(first,a,token)!=ORCHARD_MATCHED || first->original || !first->retired ||
        !orchard_registration_valid(&first->result) || first->result.sampled_ns>bound_ns ||
        !__atomic_compare_exchange_n(&p->armed,&unused,1,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) return 0;
    p->original=first;
    p->startup=first->startup;
#ifdef ORCHARD_PEER_STATION
    __builtin_memcpy(p->station,first->station,sizeof(p->station));
#endif
    p->bound_ns=bound_ns;
    p->link=first->link;
    p->token=token+3;
    orchard_stamp(a,p->generation);
    void *expected=(void *)first;
    if (!orchard_same_association(a,p->link) || !orchard_worker_origin(p,a) ||
        !orchard_clock_now(a,&p->requested_ns) || p->requested_ns<bound_ns ||
        __atomic_load_n(&p->box.cancelled,__ATOMIC_ACQUIRE) ||
        !__atomic_compare_exchange_n(&a->orchard_probe_slot,&expected,p,0,__ATOMIC_RELEASE,__ATOMIC_RELAXED)) {
        orchard_mailbox_cancel(&p->box);
        return 0;
    }
    return 1;
}

static inline int orchard_worker_record(mlan_adapter *a,const orchard_probe *p,
                                        orchard_peer_registration *out)
{
    t_u64 now=0;
    if (!orchard_clock_now(a,&now) || !orchard_worker_confirm(p,a,now) ||
        !orchard_worker_continuity(p,a) || !orchard_commands_drained(a,MTRUE) ||
        !orchard_clock_connected(a->priv[0]) || a->priv[1]->tx_pause ||
        a->priv[0]->curr_bss_params.bss_descriptor.channel!=p->reads.channel ||
        __builtin_memcmp(a->priv[0]->curr_bss_params.bss_descriptor.mac_address,p->reads.bssid,6))
        return 0;
    orchard_peer_registration r={0};
    r.epoch[0]=p->generation[0];
    r.epoch[1]=p->generation[1];
    r.association=p->link;
    r.probe=p->token;
    r.adapter=(uintptr_t)a;
    r.requested_ns=p->requested_ns;
    r.sampled_ns=now;
    r.channel=p->reads.channel;
    __builtin_memcpy(r.local,p->reads.local,sizeof(r.local));
    __builtin_memcpy(r.bssid,p->reads.bssid,6);
    if (!orchard_registration_valid(&r) || (p->original &&
        !orchard_registration_renewed(&p->original->result,&r,p->bound_ns))) return 0;
    *out=r;
    return 1;
}

/* Still holding the main processing token but no spin lock. Only a new
 * pending command warrants another dispatch. WAIT must not spin the loop. */
static inline int orchard_worker_step(mlan_adapter *a)
{
    if (!a || a->mlan_processing!=MTRUE || a->hw_status!=WlanHardwareStatusReady)
        return 0;
    orchard_probe *p=__atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE);
#ifdef ORCHARD_PEER_DEMAND
    if (!p || p->retired) return 0;
    // A quiet port does not need station fields, a clock read or a queue
    // walk on every frame. Revalidate all of them before the first GET.
    if (p->held_ns && !p->requested_ns && !__atomic_load_n(&p->box.cancelled,__ATOMIC_ACQUIRE)) {
        const t_u64 stamp=__atomic_load_n(&p->family_ns,__ATOMIC_ACQUIRE);
        if (stamp==~(t_u64)0) return 0;
        if (p->original || p->held_token!=p->token || stamp<p->held_ns) orchard_mailbox_cancel(&p->box);
        else p->requested_ns=stamp;
    }
    if (!orchard_commands_drained(a,MTRUE)) return 0;
#else
    if (!p || p->retired || !orchard_commands_drained(a,MTRUE)) return 0;
#endif
    t_u64 now=0;
    if (!orchard_worker_continuity(p,a) ||
        !orchard_clock_now(a,&now) || now<p->requested_ns || now-p->requested_ns>=100000000)
        orchard_mailbox_cancel(&p->box);
    enum orchard_pair_state state=orchard_probe_drain(p,a,p->token,MTRUE);
    if (state==ORCHARD_PAIR_SUBMITTED) return 1;
    if (state==ORCHARD_PAIR_WAIT) return 0;
    /* Historical observation only. Never unlock data, select a channel,
     * change an address or advertise an AWDL interface from this result. */
    int ok=state==ORCHARD_PAIR_READY && orchard_worker_confirm(p,a,now) &&
        orchard_worker_record(a,p,&p->result) && p->result.sampled_ns>=now;
    __atomic_store_n(&p->observation,ok ? ORCHARD_MATCHED : ORCHARD_REJECTED,__ATOMIC_RELEASE);
    return 0;
}
