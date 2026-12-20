// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#if !defined(ORCHARD_CHANNEL_MAP) || !defined(ORCHARD_PEER_POLICY) || !defined(ORCHARD_PEER_FUSION)
#error "Only the independent paired clock observer"
#endif
#include "PeerPolicy.h"
#include "PeerQueue.h"
#include "PeerMailbox.h"

/* These requests sample the associated station, not an AWDL packet.
 * The ordinary one-port timebase and peer prediction owner keep their
 * own storage. No timebase request can become a policy or channel SET. */
static inline int orchard_sample_link(const mlan_adapter *a,const orchard_policy_query *q)
{
    const orchard_tsf_trial *t=&q->sample;
    const orchard_secondary *s=__atomic_load_n(&a->orchard_secondary_owner,__ATOMIC_ACQUIRE);
    const unsigned phase=orchard_policy_phase(q);
    const unsigned expected=phase==ORCHARD_POLICY_ENABLED ? ORCHARD_POLICY_ON : ORCHARD_POLICY_OFF;
    return a->mlan_processing==MTRUE && a->card_type==CARD_TYPE_PCIE8897 && q->measure==1 &&
        (phase==ORCHARD_POLICY_ENABLED || phase==ORCHARD_POLICY_DISABLED) &&
        orchard_channel_hint(s,a)==ORCHARD_BIT_SET && s->host==a->pmoal_handle &&
        !__atomic_load_n(&s->active,__ATOMIC_ACQUIRE) && s->notified && !s->failed && s->finished &&
        s->issued==s->completed && orchard_policy_result(q,a,&q->request,q->token,MLAN_STATUS_SUCCESS)==expected &&
        orchard_data_current(a,a->priv[1],s->epoch) &&
        !__builtin_memcmp(s->local,q->ports[1],sizeof(s->local)) &&
        t->generation==q->association && !__builtin_memcmp(t->country,a->country_code,sizeof(t->country));
}

/* Called only after the regular GET_TSF validator checked the station,
 * command tag, byte counts, request, sent payload and association. */
static inline int orchard_sample_witness(mlan_adapter *a,const HostCmd_DS_COMMAND *reply,
                                         const mlan_ioctl_req *r)
{
    orchard_policy_query *q=&a->orchard_policy;
    const orchard_tsf_trial *t=&q->sample;
    const unsigned i=r==&t->io[1].request;
    if (r!=&t->io[i].request) return 1;
    if (orchard_tsf_phase(t)!=(i ? ORCHARD_TSF_SECOND : ORCHARD_TSF_FIRST) ||
        !orchard_sample_link(a,q) || !orchard_tsf_valid(&t->io[i],i) || q->witnessed[i] ||
        !orchard_data_current(a,a->priv[1],a->curr_cmd->orchard_cmd)) return 0;
    q->witnessed[i]=wlan_le64_to_cpu(reply->params.tsf.tsf);
    return 1;
}

/* May run under the command lock. Never start a command here. */
static inline int orchard_sample_return(mlan_adapter *a,const mlan_ioctl_req *r,mlan_status status)
{
    orchard_tsf_trial *t=&a->orchard_policy.sample;
    if (r!=&t->io[0].request && r!=&t->io[1].request) return 0;
    t_u64 now=0;
    if (!orchard_clock_now(a,&now)) status=MLAN_STATUS_FAILURE;
    return orchard_tsf_complete(t,r,status,t->generation,now);
}

static inline int orchard_sample_report(orchard_policy_query *q,unsigned result)
{
    const orchard_tsf_trial *t=&q->sample;
    const orchard_tsf_io *first=&t->io[0],*second=&t->io[1];
    t_u64 report=(t_u64)2<<56;
    if (result==ORCHARD_TSF_SLOW) report=(t_u64)3<<56;
    if (result==ORCHARD_TSF_DISAGREE) report=(t_u64)4<<56;
    if (result==ORCHARD_TSF_MATCH) {
        const t_u64 delta=second->data.param.misc_tsf-first->data.param.misc_tsf;
        report=((t_u64)5<<56) | (delta<<40) |
            ((second->after-second->before)<<20) | (first->after-first->before);
    }
    __atomic_store_n(&q->clock_report,report,__ATOMIC_RELEASE);
    return 0;
}

static inline void orchard_sample_begin(mlan_adapter *a,t_u64 now)
{
    orchard_policy_query *q=&a->orchard_policy;
    if (!q->measure) return;
    if (q->association>=(~(t_u32)0) || !orchard_tsf_arm(&q->sample,(t_u32)q->association,now)) {
        orchard_sample_report(q,ORCHARD_TSF_FAILED);
        return;
    }
    __builtin_memcpy(q->sample.country,a->country_code,sizeof(q->sample.country));
}

static inline int orchard_sample_worker(mlan_adapter *a)
{
    orchard_policy_query *q=&a->orchard_policy;
    if (!q->measure || __atomic_load_n(&q->clock_report,__ATOMIC_ACQUIRE)) return 0;
    orchard_tsf_trial *t=&q->sample;
    const unsigned state=orchard_tsf_phase(t);
    if (state==ORCHARD_TSF_FIRST || state==ORCHARD_TSF_SECOND || state==ORCHARD_TSF_COMPLETING) return 0;
    if (!orchard_commands_drained(a,MTRUE)) return 0;
    const orchard_probe *p=__atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE);
    t_u32 generation=0;
    t_u64 now=0;
    if ((state!=ORCHARD_TSF_READY && state!=ORCHARD_TSF_DONE1 && state!=ORCHARD_TSF_DONE2) ||
        !orchard_sample_link(a,q) || !a->callbacks.orchard_clock_owner ||
        !a->callbacks.orchard_clock_claims || a->callbacks.orchard_clock_owner(a->pmoal_handle,&generation) ||
        (p && (!p->retired || __atomic_load_n(&p->box.active,__ATOMIC_ACQUIRE))) ||
        !orchard_clock_now(a,&now) || now<t->armed || now-t->armed>65000000)
        return orchard_sample_report(q,ORCHARD_TSF_FAILED);
    const unsigned n=state==ORCHARD_TSF_DONE2 ? 2 : state==ORCHARD_TSF_DONE1;
    for (unsigned i=0;i<n;++i) {
        const orchard_tsf_io *io=&t->io[i];
        if (!q->witnessed[i] || io->data.param.misc_tsf!=q->witnessed[i] || !orchard_tsf_valid(io,i) ||
            io->request.data_read_written!=__builtin_offsetof(mlan_ds_misc_cfg,param.misc_tsf)+sizeof(t_u64) ||
            !io->before || io->before>=io->after || now<io->after) return orchard_sample_report(q,ORCHARD_TSF_FAILED);
        if (io->after-io->before>1000000) return orchard_sample_report(q,ORCHARD_TSF_SLOW);
    }
    if (n==2) return orchard_sample_report(q,orchard_tsf_compare(&t->io[0],&t->io[1]));
    if (now==(n ? t->io[0].after : t->armed)) return 0;

    orchard_tsf_io *io=&t->io[n];
    mlan_ioctl_req *r=&io->request;
    if (io->before || io->after || r->pbuf || q->witnessed[n] ||
        a->callbacks.orchard_clock_claims(a->pmoal_handle,r)) return orchard_sample_report(q,ORCHARD_TSF_FAILED);
    r->req_id=MLAN_IOCTL_MISC_CFG;
    r->action=MLAN_ACT_GET;
    r->reserved_1=n+1;
    r->buf_len=sizeof(io->data);
    r->pbuf=(t_u8 *)&io->data;
    io->data.sub_command=MLAN_OID_MISC_GET_TSF;
    io->before=now;
    if (!orchard_tsf_move(t,state,n ? ORCHARD_TSF_SECOND : ORCHARD_TSF_FIRST) ||
        mlan_ioctl(a,r)!=MLAN_STATUS_PENDING) return orchard_sample_report(q,ORCHARD_TSF_FAILED);
    return 1;
}
