// SPDX-License-Identifier: GPL-2.0-only
#pragma once

// Normalize the six typed Apple preferences retained by the gate. The
// fixed AW, presence and enable values were required at SET, not inferred
// from the inbound action. There is no request address on the radio side.
static inline int orchard_follow_record(const orchard_follow_plan *plan,
        enum orchard_sync_key key,orchard_sync_request *out)
{
    __builtin_memset(out,0,sizeof(*out));
    out->key=key;
    out->count=orchard_sync_size(key);
    t_u8 *p=out->bytes;
    p[0]=1;
    switch (key) {
    case OrchardSyncEnable: p[8]=1; break;
    case OrchardSyncParams:
        p[4]=p[8]=p[12]=16;
        p[16]=(t_u8)plan->period;
        p[17]=(t_u8)(plan->period>>8);
        break;
    case OrchardSyncState:
        p[4]=1;
        __builtin_memcpy(p+8,plan->source.master,6);
        p[16]=plan->mode;
        break;
    case OrchardSyncPresence: p[4]=4; break;
    case OrchardSyncChannel: p[4]=plan->channel; break;
    case OrchardSyncSequence: __builtin_memcpy(p,plan->slots,sizeof(plan->slots)); break;
    default: return 0;
    }
    return 1;
}

static inline int orchard_follow_owned(const mlan_adapter *a,const orchard_probe *p)
{
    const orchard_prediction *s=&p->prediction;
    return __atomic_load_n(&s->follow.state,__ATOMIC_ACQUIRE)==OrchardFollowTaken &&
        __atomic_load_n(&s->target.phase,__ATOMIC_ACQUIRE)==OrchardPredictArmed &&
        __atomic_load_n(&a->orchard_aw.prediction,__ATOMIC_ACQUIRE)==&s->target &&
        __atomic_load_n(&a->orchard_aw.change_phase,__ATOMIC_ACQUIRE)==&p->change.phase &&
        __atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE)==p &&
        !__atomic_load_n(&p->box.cancelled,__ATOMIC_ACQUIRE) &&
        !__builtin_memcmp(s->country,a->country_code,sizeof(s->country)) &&
        orchard_worker_pair(p,a) && a->mlan_processing==MTRUE && !a->mlan_rx_processing;
}

// This transaction belongs to the already-copied election, not an IOCTL
// waiting on the gate. No firmware access or callback in the loop.
static __attribute__((noinline)) int orchard_follow_apply(mlan_adapter *a,orchard_probe *p)
{
    static const enum orchard_sync_key keys[]={OrchardSyncChannel,OrchardSyncParams,
        OrchardSyncPresence,OrchardSyncSequence,OrchardSyncState,OrchardSyncEnable};
    orchard_prediction *s=&p->prediction;
    orchard_follower *f=&s->follow;
    const orchard_aw_grant *g=&s->target.grant;
    const orchard_boundary *b=&s->local.proof.boundary;
    t_u64 now=s->last_ns;
    t_u8 country[]={s->country[0],s->country[1]};
    t_u16 mask=0;
    if (!f->locked || !s->local.context || !s->local.read_local || !f->resume ||
        !orchard_follow_advance(f,OrchardFollowReady,OrchardFollowTaken) ||
        !orchard_follow_owned(a,p) || !orchard_follow_valid(f,&p->result,&f->plan,now) ||
        b->generation!=s->clock_generation || b->policy!=s->policy || !b->upper_ns ||
        b->ordinal!=f->ordinal ||
#ifdef ORCHARD_PEER_EMBEDDED
        b->ordinal<=s->samples[0].timing.counter || b->ordinal-s->samples[0].timing.counter>4 ||
        (t_u16)b->ordinal!=s->samples[1].timing.counter ||
#else
        b->ordinal>65536 ||
#endif
        b->lower_ns>=f->start_ns+16384000 || b->upper_ns<f->start_ns+16384000 ||
        f->source.confirmed_ns!=s->confirmed_ns || !orchard_aw_same_peer(&s->peer,&g->peer) ||
        __builtin_memcmp(f->source.master,g->master,6) || __builtin_memcmp(g->master,s->peer.remote,6) ||
        !orchard_local_active_mask(f->plan.slots,sizeof(f->plan.slots),g->peer.channel,&mask) ||
        !(mask&(1u<<(((b->ordinal+1)/4)%16))) || !orchard_aw_settled(&a->orchard_aw) ||
        a->orchard_aw.policy!=s->policy || a->orchard_aw.control.seen || a->orchard_aw.local.revision)
        return 0;
    for (unsigned i=0;i<sizeof(keys)/sizeof(keys[0]);++i) {
        orchard_sync_request normalized;
        uint64_t ticket=0;
        if (!orchard_follow_record(&f->plan,keys[i],&normalized) ||
            !orchard_change_clock(a,p,g,country,&now) || !orchard_follow_owned(a,p) ||
            !orchard_change_offer(&p->change,&p->publication,&p->result,&normalized,now,&ticket) ||
            !orchard_worker_apply(a) || !orchard_follow_owned(a,p) ||
            !orchard_change_clock(a,p,g,country,&now) ||
            orchard_change_status(&p->change,&p->result,now,ticket)!=OrchardChangeCanConfirm ||
            !orchard_change_confirm(&p->change,&p->publication,&p->result,&normalized,now,ticket) ||
            a->orchard_aw.policy!=s->policy+1+i) return 0;
    }
    s->last_ns=now;
    return orchard_follow_owned(a,p) && orchard_aw_settled(&a->orchard_aw) &&
        orchard_aw_configured(&a->orchard_aw.control,g) &&
        orchard_boundary_current(b,s->clock_generation,b->ordinal+1,a->orchard_aw.policy,
                                 s->calibration.io[1].sample.after_ns,g->slot.start_ns) &&
        f->resume(s->local.context,p->token,0,0,0);
}
