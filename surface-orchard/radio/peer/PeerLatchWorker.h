// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerLatchReply.h"

/* Query only the registered secondary BSS between the two ordinary
 * station clocks. A controller that cannot answer on this BSS is not
 * retried through the station, and no receive time is inferred. */
static __attribute__((noinline)) int orchard_latch_query(mlan_adapter *a,orchard_probe *p,unsigned phase)
{
    orchard_prediction *s=&p->prediction;
    const int lead=phase==OrchardPredictLead;
    if ((!lead && phase!=OrchardPredictReceived) || !s->measure || s->count>=2 ||
        !s->bracketed || !orchard_predict_time(a,p,lead) ||
        !(__atomic_load_n(&s->home,__ATOMIC_ACQUIRE)&OrchardHomeOpened) ||
        s->filter.probe!=p->token || !a->priv[1]->ops.prepare_cmd ||
        !a->priv[1]->ops.process_cmdresp || !a->callbacks.moal_ioctl_complete ||
        a->priv[1]->media_connected || a->priv[1]->port_open ||
        __atomic_load_n(&s->filter.phase,__ATOMIC_ACQUIRE)!=OrchardActionOpen ||
        __atomic_load_n(&s->filter.window,__ATOMIC_ACQUIRE)!=s->count+1)
        return orchard_predict_publish(s,OrchardPredictRetired);

    const orchard_clock_pair *pair=&s->anchors[s->count];
    const unsigned n=2*s->count+!lead;
    orchard_peer_latch *edge=&s->edges[n];
    mlan_ioctl_req *r=&edge->request;
    if (pair->issued!=1 || pair->consumed || pair->discard || !pair->io[0].sample.tsf_us ||
        pair->io[0].sample.token!=p->token+3+2*s->count ||
        !orchard_predict_clock_owner_free(a,pair) ||
        a->callbacks.orchard_clock_claims(a->pmoal_handle,r))
        return orchard_predict_publish(s,OrchardPredictRetired);
    if (!orchard_predict_clock_drained(a) || s->last_ns<=pair->io[0].sample.after_ns) {
        (void)orchard_predict_publish(s,phase);
        return 0;
    }
    const t_u32 state=__atomic_load_n(&edge->state,__ATOMIC_ACQUIRE);
    if (state==OrchardLatchEmpty) {
        if (edge->before_ns || edge->after_ns || edge->us || r->pbuf ||
            (!lead && (!s->pending.stamp.early_ns || s->pending.stamp.period_ns ||
             !s->edges[n-1].after_ns || s->last_ns<=s->edges[n-1].after_ns)))
            return orchard_predict_publish(s,OrchardPredictRetired);
        r->req_id=MLAN_IOCTL_MISC_CFG;
        r->bss_index=1;
        r->reserved_1=p->token;
        r->action=MLAN_ACT_GET;
        r->pbuf=(t_u8 *)&edge->body;
        r->buf_len=sizeof(edge->body);
        edge->body=MLAN_OID_MISC_GET_TSF;
        if (!orchard_latch_request(p,n,r) || !orchard_predict_time(a,p,lead) ||
            !orchard_predict_clock_drained(a)) return orchard_predict_publish(s,OrchardPredictRetired);
        edge->before_ns=s->last_ns;
        __atomic_store_n(&edge->state,OrchardLatchSent,__ATOMIC_RELEASE);
        if (!orchard_predict_publish(s,phase)) return 0;
        __atomic_store_n(&s->clock_active,OrchardLatchBase+n,__ATOMIC_RELEASE);
        if (orchard_latch_cell(a->priv[1],r)==edge &&
            wlan_prepare_cmd(a->priv[1],HostCmd_CMD_GET_TSF,HostCmd_ACT_GEN_GET,0,r,MNULL)
                ==MLAN_STATUS_SUCCESS) return 1;
        (void)orchard_latch_complete(p,a,r,MLAN_STATUS_FAILURE);
        (void)orchard_predict_move(s,phase,OrchardPredictRetired);
        return 0;
    }
    if (state!=OrchardLatchDone || !orchard_latch_request(p,n,r) || !edge->us ||
        !edge->before_ns || edge->after_ns || s->last_ns<=edge->before_ns ||
        s->last_ns-edge->before_ns>1000000)
        return orchard_predict_publish(s,OrchardPredictRetired);
    edge->after_ns=s->last_ns;
    if (lead) {
        (void)orchard_predict_publish(s,OrchardPredictListening);
        return 0;
    }

    /* A reply reports whole microseconds, never the host completion
     * time. Keep the full quantization interval. No narrow-counter epoch
     * can be proven by these commands. Neither sender timestamp is used. */
    for (unsigned i=0;i<2;++i) {
        const unsigned j=2*s->count+i;
        const orchard_peer_latch *e=&s->edges[j];
        if (__atomic_load_n(&e->state,__ATOMIC_ACQUIRE)!=OrchardLatchDone || !e->us ||
            e->us>=(~(t_u64)0)/1000 || !orchard_latch_request(p,j,&e->request))
            return orchard_predict_publish(s,OrchardPredictRetired);
        s->witnesses[i]=(orchard_cross_event){s->peer,j+1,p->link,0,e->before_ns,e->after_ns,
                                              {e->us*1000,(e->us+1)*1000,0}};
    }
    const orchard_cross_event *x=&s->witnesses[0],*y=&s->witnesses[1];
    const orchard_rx_stamp *rx=&s->pending.stamp;
    const int ok=orchard_witness_ready(s,s->count+1,x,y,s->last_ns) &&
        x->stamp.late_ns<rx->early_ns && rx->early_ns<rx->late_ns &&
        rx->late_ns<y->stamp.early_ns && y->stamp.late_ns-rx->early_ns<=1000000;
    (void)orchard_predict_publish(s,ok ? OrchardPredictTrail : OrchardPredictRetired);
    return 0;
}

/* Do not assume that the two firmware clocks share an epoch. Each
 * actual value must lie within the independently measured station
 * interval. The full cross-clock and descriptor checks still follow. */
static inline int orchard_latch_aligned(const orchard_probe *p,const orchard_clock_pair *pair)
{
    const orchard_prediction *s=&p->prediction;
    if (!s->measure || s->count>=2 || pair!=&s->anchors[s->count] ||
        __atomic_load_n(&s->clock_active,__ATOMIC_ACQUIRE)) return 0;
    for (unsigned i=0;i<2;++i) {
        const unsigned n=2*s->count+i;
        const orchard_peer_latch *edge=&s->edges[n];
        const orchard_cross_event *w=&s->witnesses[i];
        t_u64 lo,hi;
        if (__atomic_load_n(&edge->state,__ATOMIC_ACQUIRE)!=OrchardLatchDone ||
            !orchard_latch_request(p,n,&edge->request) ||
            !edge->us || edge->us>=(~(t_u64)0)/1000 ||
            w->serial!=n+1u || w->generation!=p->link || w->stamp.period_ns || w->era_ns ||
            w->before_ns!=edge->before_ns || w->after_ns!=edge->after_ns ||
            w->stamp.early_ns!=edge->us*1000 || w->stamp.late_ns!=(edge->us+1)*1000 ||
            !orchard_cross_interval(&pair->io[0].sample,&pair->io[1].sample,
                                     w->before_ns,w->after_ns,s->ppm,&lo,&hi) ||
            edge->us<lo || edge->us+1>hi) return 0;
    }
    return 1;
}
