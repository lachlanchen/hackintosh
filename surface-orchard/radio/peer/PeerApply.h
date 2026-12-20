// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerTarget.h"
#if !defined(ORCHARD_HOST_MAILBOX) || !defined(ORCHARD_PEER_CORE)
#error "Isolated paired worker only"
#endif
#include "PeerWorker.h"
#include "PeerTimeline.h"

/* Only while holding MLAN's main processing token, never from the
 * command gate. A remote prediction is not permission to transmit. */
static inline int orchard_change_station(mlan_adapter *a,orchard_probe *p,
                                          const orchard_aw_grant *g,t_u8 country[2])
{
    t_u8 plan[166]={0},cc[2]={0};
    if (!g || !orchard_worker_pair(p,a) || a->mlan_processing!=MTRUE ||
        __atomic_load_n(&p->change.phase,__ATOMIC_ACQUIRE)==OrchardChangeCancelled ||
        a->card_type!=CARD_TYPE_PCIE8897 || !orchard_clock_connected(a->priv[0]) ||
        !orchard_home_usable(a,&g->peer,&g->slot) ||
        !orchard_sync_master(g->master,&g->peer) ||
        !__builtin_memcmp(g->master,p->result.local[0],6) ||
        !__builtin_memcmp(g->master,p->result.bssid,6) ||
        g->peer.epoch[0]!=p->result.epoch[0] || g->peer.epoch[1]!=p->result.epoch[1] ||
        g->peer.association!=p->result.association || g->peer.channel!=p->result.channel ||
        __builtin_memcmp(g->peer.local,p->result.local[1],6) ||
        __builtin_memcmp(a->priv[0]->curr_addr,p->result.local[0],6) ||
        __builtin_memcmp(g->slot.bssid,p->result.bssid,6) ||
        orchard_radio_plan(a,plan,cc)!=1 || plan[g->peer.channel]!=1 ||
        cc[0]<'A' || cc[0]>'Z' || cc[1]<'A' || cc[1]>'Z') return 0;
    if (!country[0] && !country[1]) __builtin_memcpy(country,cc,2);
    return !__builtin_memcmp(cc,country,2);
}

static inline int orchard_change_clock(mlan_adapter *a,orchard_probe *p,
                                       const orchard_aw_grant *g,t_u8 country[2],t_u64 *stamp)
{
    return orchard_change_station(a,p,g,country) &&
        orchard_home_current(a,&g->peer,&g->slot,*stamp,stamp) &&
        orchard_change_station(a,p,g,country);
}

/* Recheck the registered prediction under the change lock too, before
 * making its target visible to the independent IO80211 queue. */
/* Only a claimed, renewed Apple port may open the initial listener
 * without a sender. This never substitutes for orchard_neighbor() in
 * a data path, a timing confirmation or a transmit decision. */
static inline int orchard_home_unbound(const mlan_adapter *a,const orchard_probe *p)
{
    const orchard_prediction *s=&p->prediction;
    const orchard_peer_binding *link=&s->peer;
    static const t_u8 empty[6]={0};
    const t_u32 history=__atomic_load_n(&s->home,__ATOMIC_ACQUIRE);
    return p->original && s->bracketed && !s->count && !s->pending.stamp.early_ns &&
        (history&OrchardHomeQueued) && !(history&OrchardHomeTimed) &&
        !__builtin_memcmp(link->remote,empty,6) && orchard_port(a,a->priv[1],1) &&
        orchard_same_association(a,link->association) && orchard_data_current(a,a->priv[1],link->epoch) &&
        (link->channel==6 || link->channel==44 || link->channel==149) &&
        !__builtin_memcmp(link->local,a->priv[1]->curr_addr,6);
}

static inline int orchard_predict_route(const mlan_adapter *a,const orchard_probe *p,int listening)
{
    const orchard_prediction *s=&p->prediction;
    const orchard_peer_binding *link=&s->peer;
    const orchard_peer_registration *r=&s->registration;
    return __atomic_load_n(&a->orchard_aw.prediction,__ATOMIC_ACQUIRE)==&s->target &&
        __atomic_load_n(&s->target.phase,__ATOMIC_ACQUIRE)==OrchardPredictOwned &&
        orchard_worker_pair(p,a) && orchard_registration_same(r,&p->result) &&
        r->sampled_ns==p->result.sampled_ns &&
        (orchard_neighbor(a,link) || (listening && orchard_home_unbound(a,p))) &&
        link->association==r->association && link->epoch[0]==r->epoch[0] &&
        link->epoch[1]==r->epoch[1] && link->channel==r->channel &&
        !__builtin_memcmp(link->local,r->local[1],6) &&
        __builtin_memcmp(link->remote,r->bssid,6) &&
        !__builtin_memcmp(a->priv[0]->curr_bss_params.bss_descriptor.mac_address,r->bssid,6) &&
        orchard_clock_connected(a->priv[0]) &&
        a->priv[0]->curr_bss_params.bss_descriptor.channel==link->channel &&
        a->card_type==CARD_TYPE_PCIE8897 && !a->enable_net_mon && !a->priv[1]->tx_pause &&
        !__builtin_memcmp(s->country,a->country_code,sizeof(s->country)) &&
        s->policy<~(t_u64)0-6 && s->latest<~(t_u64)0-1 &&
        a->orchard_aw.policy==s->policy && a->orchard_aw.latest==s->latest &&
        !a->orchard_aw.control.seen && !a->orchard_aw.local.revision &&
        __atomic_load_n(&p->change.phase,__ATOMIC_ACQUIRE)==OrchardChangeUnbound;
}

static inline int orchard_predict_current(const mlan_adapter *a,const orchard_probe *p)
{
    return orchard_predict_route(a,p,0);
}

/* Arm once per independently projected home interval. A replacement
 * always retires all earlier controls, even for the same addresses. */
static inline int orchard_worker_target_since(mlan_adapter *a,const orchard_aw_grant *g,t_u64 floor)
{
    if (!a || a->mlan_processing!=MTRUE) return 0;
    orchard_probe *p=__atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE);
    orchard_aw_state *s=&a->orchard_aw;
    const orchard_prediction_slot *bound=__atomic_load_n(&s->prediction,__ATOMIC_ACQUIRE);
    if (bound && (!p || bound!=&p->prediction.target || g!=&bound->grant ||
                  !orchard_predict_current(a,p))) return 0;
    orchard_aw_revoke(s);
    t_u32 *owner=__atomic_load_n(&s->change_phase,__ATOMIC_ACQUIRE);
    if (!p || !p->original || (owner && owner!=&p->change.phase)) {
        orchard_aw_disconnected(s);
        return 0;
    }
    orchard_change *c=&p->change;
    __atomic_store_n(&s->change_phase,&c->phase,__ATOMIC_RELEASE);
    if (!orchard_change_take(c)) {
        orchard_change_cancel(c,&p->publication);
        return 0;
    }
    const t_u32 prior=__atomic_load_n(&c->phase,__ATOMIC_ACQUIRE);
    t_u8 country[2]={0};
    t_u64 mark=c->last_ns>p->result.sampled_ns ? c->last_ns : p->result.sampled_ns;
    if (floor>mark) mark=floor;
    const t_u64 policy=s->policy,revision=s->latest;
    int ok=(prior==OrchardChangeUnbound || prior==OrchardChangeIdle) &&
           c->ticket!=~(t_u64)0 && orchard_change_clock(a,p,g,country,&mark) &&
           s->policy==policy && s->latest==revision &&
           bound==__atomic_load_n(&s->prediction,__ATOMIC_ACQUIRE) &&
           (!bound || orchard_predict_current(a,p));
    if (ok) {
        c->target=*g;
        c->registration=p->result;
        c->policy=s->policy;
        c->seen=0;
        __builtin_memcpy(c->country,country,2);
        c->last_ns=mark;
        __atomic_store_n(&c->until_ns,g->slot.end_ns-g->slot.worst_ns,__ATOMIC_RELEASE);
        ok=orchard_change_move(c,prior,OrchardChangeIdle);
    }
    if (!ok) orchard_change_cancel(c,&p->publication);
    orchard_change_drop(c);
    return ok;
}

static inline int orchard_worker_target(mlan_adapter *a,const orchard_aw_grant *g)
{
    return orchard_worker_target_since(a,g,0);
}

static inline int orchard_worker_apply(mlan_adapter *a)
{
    if (!a || a->mlan_processing!=MTRUE) return 0;
    orchard_aw_state *s=&a->orchard_aw;
    t_u32 *owner=__atomic_load_n(&s->change_phase,__ATOMIC_ACQUIRE);
    if (!owner) return 0;
    orchard_probe *p=__atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE);
    if (!p || owner!=&p->change.phase) {
        orchard_aw_disconnected(s);
        return 0;
    }
    orchard_change *c=&p->change;
    const t_u32 seen=__atomic_load_n(owner,__ATOMIC_ACQUIRE);
    if (seen==OrchardChangeUnbound || seen==OrchardChangeIdle || !orchard_change_take(c)) return 0;
    const t_u32 phase=__atomic_load_n(owner,__ATOMIC_ACQUIRE);
    if (phase==OrchardChangeUnbound || phase==OrchardChangeIdle) {
        orchard_change_drop(c);
        return 0;
    }
    int ok=0;
    const orchard_sync_request *r=&c->request;
    const orchard_aw_grant *g=&c->target;
    const int disable=r->key==OrchardSyncEnable && !orchard_local_word(r->bytes+8);
    t_u64 policy=c->policy;
    t_u8 fields=c->seen;
    if (phase==OrchardChangeQueued && !disable) {
        ++policy;
        fields|=(t_u8)r->key;
    } else if (disable) fields=0;
    if ((phase==OrchardChangeQueued || phase==OrchardChangeApplied) &&
        phase==__atomic_load_n(owner,__ATOMIC_ACQUIRE) && c->ticket &&
        orchard_change_bytes(r) && c->country[0] && c->country[1] &&
        orchard_change_live(c,&p->result,c->last_ns) &&
        orchard_change_clock(a,p,g,c->country,&c->last_ns) &&
        orchard_change_live(c,&p->result,c->last_ns) &&
        c->seen==s->control.seen && c->policy==s->policy &&
        (phase==OrchardChangeApplied ||
         orchard_aw_update(a,&g->peer,r->key,r->bytes,r->count)) &&
        (!(s->control.seen&OrchardSyncState) || !__builtin_memcmp(s->control.master,g->master,6)) &&
        orchard_change_clock(a,p,g,c->country,&c->last_ns) &&
        orchard_change_live(c,&p->result,c->last_ns) &&
        s->policy==policy && s->control.seen==fields &&
        __atomic_load_n(&s->change_phase,__ATOMIC_ACQUIRE)==owner) {
        c->policy=policy;
        c->seen=fields;
        ok=orchard_change_move(c,phase,OrchardChangeApplied);
    }
    if (!ok) {
        orchard_change_cancel(c,&p->publication);
        orchard_aw_revoke(s);
        __builtin_memset(&c->request,0,sizeof(c->request));
        __builtin_memset(&c->target,0,sizeof(c->target));
        __atomic_store_n(&c->until_ns,0,__ATOMIC_RELEASE);
        orchard_change_move(c,OrchardChangeCancelled,OrchardChangeUnbound);
    }
    orchard_change_drop(c);
    return ok;
}
