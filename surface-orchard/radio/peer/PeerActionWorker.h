// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerPrediction.h"
#include "PeerGroupWorker.h"

/* Never go through the public misc IOCTL. It overwrites the local mask
 * before knowing if firmware even accepted the request. The secondary
 * MAC has no generic management client and never forwards a raw event. */
static inline int orchard_action_issue(mlan_adapter *a,orchard_probe *p,unsigned step)
{
    orchard_action_io *io=&p->prediction.filter;
    if (step>=OrchardActionSteps || io->slots[step].pbuf || io->probe!=p->token ||
        !a->callbacks.moal_unaligned_access.moal_read_u32 ||
        !orchard_group_idle(a,p) || a->enable_net_mon || a->priv[1]->mgmt_frame_passthru_mask)
        return 0;
    const t_u16 action=orchard_action_set(step) ? HostCmd_ACT_GEN_SET : HostCmd_ACT_GEN_GET;
    orchard_action_body *body=&io->body[step];
    mlan_ioctl_req *r=&io->slots[step];
    body->sub_command=MLAN_OID_MISC_RX_MGMT_IND;
    body->mask=step==OrchardActionInstall ? OrchardActionMask : 0;
    r->bss_index=1;
    r->action=orchard_action_set(step) ? MLAN_ACT_SET : MLAN_ACT_GET;
    r->req_id=MLAN_IOCTL_MISC_CFG;
    r->pbuf=(t_u8 *)body;
    r->buf_len=sizeof(*body);
    r->reserved_1=io->probe;
    if (!orchard_action_request(io,step,r) || !orchard_worker_pair(p,a) ||
        (step<=OrchardActionInspect && !orchard_predict_route(a,p,1))) return 0;
    io->step=step;
    __atomic_store_n(&io->phase,orchard_action_state(step,OrchardActionSent),__ATOMIC_RELEASE);
    return wlan_prepare_cmd(a->priv[1],HostCmd_CMD_RX_MGMT_IND,action,0,r,&body->mask)==MLAN_STATUS_SUCCESS;
}

static inline void orchard_action_end(orchard_prediction *s,unsigned status,unsigned target)
{
    __atomic_store_n(&s->filter.window,status==OrchardActionOpen ? 1 : 0,__ATOMIC_RELEASE);
    __atomic_store_n(&s->filter.phase,status,__ATOMIC_RELEASE);
    (void)orchard_predict_publish(s,target);
}

/* On the serialized main worker, only after command drain. A verified
 * zero baseline permits a single action-only subscription. If its SET
 * was ambiguous, first read it back: do not clear a different mask.
 * Recovery may finish a retired transaction but cannot reopen it. */
static inline int orchard_action_worker(mlan_adapter *a)
{
    if (!a || a->mlan_processing!=MTRUE) return 0;
    orchard_probe *p=__atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE);
    if (!p || !p->original) return 0;
    orchard_prediction *s=&p->prediction;
    orchard_action_io *io=&s->filter;
    const t_u32 state=__atomic_load_n(&io->phase,__ATOMIC_ACQUIRE);
    const unsigned phase=state&255;
    if (phase==OrchardActionSent || phase==OrchardActionEcho ||
        phase==OrchardActionUncertain || phase==OrchardActionReleased) return 0;
    unsigned prior=__atomic_load_n(&s->target.phase,__ATOMIC_ACQUIRE);
    if (prior==OrchardPredictQueued || prior==OrchardPredictLatched) {
        // A busy station keeps its place. Revalidate after the gate's
        // handoff; neither a queued request nor a receipt owns the radio.
        const int current=orchard_worker_pair(p,a);
        if (current && !orchard_group_idle(a,p)) return 0;
        if (!orchard_predict_move(s,prior,OrchardPredictOwned)) return 0;
        if (current && prior==OrchardPredictQueued && phase==OrchardActionIdle && !io->probe)
            (void)orchard_predict_bind_owned(a,p);
        else if (current && prior==OrchardPredictLatched && phase==OrchardActionOpen &&
                 io->probe==p->token && __atomic_load_n(&io->window,__ATOMIC_ACQUIRE)==s->count+1)
            (void)orchard_predict_confirm_owned(a,p,&s->latches[0],&s->latches[1]);
        else
            (void)orchard_predict_publish(s,OrchardPredictRetired);
        prior=__atomic_load_n(&s->target.phase,__ATOMIC_ACQUIRE);
        // A new receipt may already be pending after publishing Listening.
        if (prior==OrchardPredictLatched || prior==OrchardPredictQueued) return 0;
    }
    if ((phase==OrchardActionIdle && prior!=OrchardPredictOpening) ||
        prior==OrchardPredictOwned) return 0;
    /* Do not wait for queues to drain on a replacement association or
     * clear that owner's filter. No command callback remains at this point. */
    if (!orchard_worker_pair(p,a) || a->enable_net_mon || a->priv[1]->mgmt_frame_passthru_mask ||
        a->priv[0]->curr_bss_params.bss_descriptor.channel!=p->result.channel ||
        __builtin_memcmp(a->priv[0]->curr_bss_params.bss_descriptor.mac_address,p->result.bssid,6)) {
        if (prior==OrchardPredictRetired || orchard_predict_move(s,prior,OrchardPredictOwned))
            orchard_action_end(s,OrchardActionUncertain,OrchardPredictRetired);
        return 0;
    }
    if (!orchard_group_idle(a,p)) return 0;
    if (prior!=OrchardPredictRetired && !orchard_predict_move(s,prior,OrchardPredictOwned)) return 0;
    const int valid=prior!=OrchardPredictRetired && orchard_predict_time(a,p,1);
    const unsigned target=valid ? prior : OrchardPredictRetired;
    unsigned next=OrchardActionSteps;
    if (phase==OrchardActionIdle) {
        if (valid && !io->probe) {
            io->probe=p->token;
            next=OrchardActionBaseline;
        }
    } else if (phase==OrchardActionOpen) {
        if (target==OrchardPredictListening || target==OrchardPredictReceived ||
            target==OrchardPredictLead || target==OrchardPredictTrail) {
            (void)orchard_predict_publish(s,target);
            return 0;
        }
        next=OrchardActionRemove;
    } else {
        const unsigned step=state>>8;
        const int ok=phase==OrchardActionDone && step==io->step && io->probe==p->token &&
            step<OrchardActionSteps && orchard_action_request(io,step,&io->slots[step]);
        const int opening=ok && target==OrchardPredictOpening;
        switch (step) {
        case OrchardActionBaseline:
            if (opening) next=OrchardActionInstall;
            break;
        case OrchardActionInstall:
            next=opening ? OrchardActionInspect : OrchardActionRecover;
            break;
        case OrchardActionInspect:
            if (opening) {
                if (__atomic_load_n(&s->home,__ATOMIC_ACQUIRE)==OrchardHomeQueued)
                    __atomic_fetch_or(&s->home,OrchardHomeOpened,__ATOMIC_RELEASE);
                orchard_action_end(s,OrchardActionOpen,
                                   s->bracketed ? OrchardPredictLead : OrchardPredictListening);
                return 0;
            }
            next=ok ? OrchardActionRemove : OrchardActionRecover;
            break;
        case OrchardActionRecover:
            if (ok) next=OrchardActionRemove;
            break;
        case OrchardActionRemove:
            next=OrchardActionVerify;
            break;
        case OrchardActionVerify:
            if (ok) {
                const int delivered=target==OrchardPredictClosing && s->count==2 && s->confirmed_ns &&
                    s->last_ns>=s->confirmed_ns && s->last_ns-s->confirmed_ns<16384000;
                orchard_action_end(s,OrchardActionReleased,
                    delivered ? OrchardPredictMeasured : OrchardPredictRetired);
                return 0;
            }
            break;
        }
        if (!ok) (void)orchard_predict_publish(s,OrchardPredictRetired);
    }
    if (next<OrchardActionSteps && orchard_action_issue(a,p,next)) {
        (void)orchard_predict_publish(s,target);
        return 1;
    }
    orchard_action_end(s,OrchardActionUncertain,OrchardPredictRetired);
    return 0;
}
