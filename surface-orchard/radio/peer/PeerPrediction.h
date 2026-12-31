// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerTarget.h"
#if !defined(ORCHARD_HOST_MAILBOX) || !defined(ORCHARD_PEER_CORE)
#error "Serialized station experiment only"
#endif
#include "PeerApply.h"
#include "PeerArrival.h"
#include "PeerCrossTime.h"
#ifdef ORCHARD_PEER_FOLLOW
#include "PeerFollowClock.h"
#include "PeerFollowWorker.h"
#endif

/* One nonmoving renewal, one prediction, no retuning.
 * The RX and main workers never wait for each other. The station owner
 * serializes policy changes, confirmations and clock IOCTL dispatch. */
static inline int orchard_predict_move(orchard_prediction *s,t_u32 from,t_u32 to)
{
    return __atomic_compare_exchange_n(&s->target.phase,&from,to,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
}

static inline int orchard_predict_publish(orchard_prediction *s,t_u32 next)
{
    const int moved=orchard_predict_move(s,OrchardPredictOwned,next);
    return moved && next!=OrchardPredictRetired;
}

static inline int orchard_predict_time(mlan_adapter *a,orchard_probe *p,int listening)
{
    orchard_prediction *s=&p->prediction;
    t_u64 now=0;
    if (!orchard_predict_route(a,p,listening) || !orchard_clock_now(a,&now) || now<s->last_ns ||
        now-s->registration.requested_ns>=100000000 || !orchard_predict_route(a,p,listening)) return 0;
    s->last_ns=now;
    return 1;
}

static inline int orchard_predict_mark(mlan_adapter *a,orchard_probe *p)
{
    return orchard_predict_time(a,p,0);
}

/* Both the queued and between-dispatch callers already own the phase.
 * A received frame cannot supply a budget or authorize a new neighbor. */
static inline int orchard_predict_bind_owned(mlan_adapter *a,orchard_probe *p)
{
    orchard_prediction *s=&p->prediction;
    orchard_prediction_slot *empty=MNULL;
    if (!s->ppm || s->ppm>1000 || !s->worst_ns || s->worst_ns>=16384000 ||
        s->last_ns<p->result.sampled_ns || !orchard_worker_pair(p,a) ||
        !__atomic_compare_exchange_n(&a->orchard_aw.prediction,&empty,&s->target,0,
            __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))
        return orchard_predict_publish(s,OrchardPredictRetired);
    s->registration=p->result;
    s->latest=a->orchard_aw.latest;
    s->policy=a->orchard_aw.policy;
    __builtin_memcpy(s->country,a->country_code,sizeof(s->country));
    return orchard_predict_publish(s,orchard_predict_time(a,p,1) ?
        OrchardPredictOpening : OrchardPredictRetired);
}

static inline int orchard_predict_begin(mlan_adapter *a,const orchard_peer_binding *link,
                                         t_u32 ppm,t_u64 worst_ns)
{
    if (!a || !link || !ppm || ppm>1000 || !worst_ns || worst_ns>=16384000 ||
        a->mlan_rx_processing || !orchard_clock_idle(a)) return 0;
    orchard_probe *p=__atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE);
    if (!orchard_worker_pair(p,a)) return 0;
    orchard_prediction *s=&p->prediction;
    if (!orchard_predict_move(s,OrchardPredictOff,OrchardPredictOwned)) return 0;
    s->peer=*link;
    s->ppm=ppm;
    s->worst_ns=worst_ns;
    s->last_ns=p->result.sampled_ns;
    return orchard_predict_bind_owned(a,p);
}

/* Only after orchard_aw_take validated this exact descriptor, its
 * source, frame and timing fields, while RX still owns all the bytes.
 * Marvell always reserves addr4. A three-address action has no addr4. */
static inline void orchard_predict_copy(orchard_management *m,const mlan_buffer *p,unsigned body)
{
    _Static_assert(__builtin_offsetof(wlan_802_11_header,addr4)==OrchardMgmtHeader,
                   "Unexpected management header");
    const t_u8 *raw=p->pbuf+p->data_offset;
    const RxPD *r=(const RxPD *)raw;
    const unsigned offset=wlan_le16_to_cpu(r->rx_pkt_offset);
    const int32_t dbm=orchard_management_signal(r->snr,r->nf);
    if (!dbm || offset>p->data_len || p->data_len-offset<=sizeof(wlan_mgmt_pkt)) return;
    const wlan_mgmt_pkt *frame=(const wlan_mgmt_pkt *)(raw+offset);
    const unsigned available=p->data_len-offset-sizeof(*frame);
    if (body<=OrchardMgmtAction || body>sizeof(m->bytes)-OrchardMgmtHeader ||
        (available!=body && available!=body+4)) return;
    __builtin_memcpy(m->bytes,&frame->wlan_header,OrchardMgmtHeader);
    __builtin_memcpy(m->bytes+OrchardMgmtHeader,raw+offset+sizeof(*frame),body);
    m->dbm=dbm;
    m->length=OrchardMgmtHeader+body;
}

#ifdef ORCHARD_RX_EVIDENCE
/* Rejected frames only. The worker has already bounded the descriptor,
 * matched its band/channel and verified the current association. Only a
 * recognizable prefix counts. Do not infer a trailer or trust this body. */
static inline void orchard_home_rejection(orchard_prediction *s,mlan_adapter *a,
        const wlan_mgmt_pkt *f,unsigned len,t_u32 reason)
{
    static const t_u8 broadcast[]={255,255,255,255,255,255};
    static const t_u8 cluster[]={0,0x25,0,0xff,0x94,0x73};
    static const t_u8 action[]={0x7f,0,0x17,0xf2,8,0x10};
    if (len<=sizeof(*f)+OrchardMgmtAction ||
        len>sizeof(*f)+OrchardMgmtAction+OrchardMgmtFields+4 ||
        wlan_le16_to_cpu(f->frm_len)!=len-sizeof(*f) ||
        wlan_le16_to_cpu(f->wlan_header.frm_ctl)!=0xd0 ||
        (wlan_le16_to_cpu(f->wlan_header.seq_ctl)&15) ||
        __builtin_memcmp(f->wlan_header.addr1,broadcast,6) ||
        __builtin_memcmp(f->wlan_header.addr3,cluster,6)) return;
    const t_u8 *body=(const t_u8 *)f+sizeof(*f);
    if (__builtin_memcmp(body,action,sizeof(action)) || (body[6]!=0 && body[6]!=3) || body[7]) return;
    orchard_peer_binding peer=s->peer;
    __builtin_memcpy(peer.remote,f->wlan_header.addr2,6);
    if (orchard_neighbor(a,&peer) && __builtin_memcmp(peer.remote,s->registration.bssid,6))
        __atomic_fetch_or(&s->home,reason,__ATOMIC_RELEASE);
}
#endif

#ifdef ORCHARD_RX_QUALITY
// Only after an intact action failed the real reader. Separate invalid
// counter intervals from errors converting the reported air position.
static __attribute__((noinline)) t_u32 orchard_aw_time_failure(const t_u8 *extra)
{
    t_u8 value[12];
    __builtin_memcpy(value,extra+__builtin_offsetof(rxpd_extra_info,timestamp),sizeof(value));
    const unsigned position=value[10]>>4;
    value[10]&=15;
    if (value[11]>3 || position>3) return OrchardTimeFormat;
    if (!(value[11]&2) || (!value[8] && !value[9])) return OrchardTimeAbsent;
    if (value[10]!=1 && value[10]!=2) return OrchardTimeFormat;
    orchard_rx_stamp check={0};
    if (!orchard_rx_timestamp(value,sizeof(value),&check)) return OrchardTimeBounds;
    return OrchardTimePosition;
}
#endif

#ifdef ORCHARD_PEER_EMBEDDED
/* Only the measured home follower uses these latches. A relayed action,
 * truncated clock or a second announcement of the same AW cannot be the
 * selected pair. Leave the filter and the original deadline untouched.
 * Never replace a retained sample or issue a query from the RX callback. */
static inline unsigned orchard_follow_arrival(orchard_prediction *s,const mlan_adapter *a,
        const mlan_buffer *p,unsigned capacity,const orchard_peer_binding *peer)
{
    if (s->count>=2) return 0;
    const unsigned body=orchard_aw_take(&s->pending,a,p,capacity,peer);
    if (!body || !s->measure || !s->bracketed ||
        !(__atomic_load_n(&s->home,__ATOMIC_ACQUIRE)&OrchardHomeQueued)) return body;
    const orchard_aw_pending *q=&s->pending;
    const orchard_aw_timing *t=&q->timing;
    const orchard_peer_latch *lead=&s->edges[2*s->count];
    if (__atomic_load_n(&lead->state,__ATOMIC_ACQUIRE)==OrchardLatchDone &&
        lead->us && lead->us<~(t_u64)0/1000 && !q->stamp.period_ns &&
        (lead->us+1)*1000<=q->stamp.early_ns && orchard_aw_direct_source(t,peer) &&
        (!s->count || t->counter!=s->samples[0].timing.counter)) return body;
    __builtin_memset(&s->pending,0,sizeof(s->pending));
    return 0;
}
#endif

/* Resolve one sender only for the Apple-created port. Read an address
 * into a temporary candidate after checking the complete ring span.
 * Only the original strict action + timestamp reader can bind it. */
static inline unsigned orchard_home_arrival(orchard_prediction *s,mlan_adapter *a,
                                            const mlan_buffer *p)
{
    const unsigned capacity=p->total_pcie_buf_len;
    if (p->data_offset>capacity || p->data_len>capacity-p->data_offset ||
        p->status_code || p->orchard_rx_seen || p->orchard_rx_revision ||
        !orchard_current(a,a->priv[1],p->orchard_rx) || p->orchard_association!=s->peer.association)
        return 0;
    const RxPD *r=orchard_ring_descriptor(a,p);
    if (!r || r->bss_type!=MLAN_BSS_TYPE_WIFIDIRECT || r->bss_num ||
        wlan_le16_to_cpu(r->rx_pkt_type)!=PKT_TYPE_MGMT_FRAME) return 0;
    const unsigned off=wlan_le16_to_cpu(r->rx_pkt_offset),len=wlan_le16_to_cpu(r->rx_pkt_length);
    const unsigned base=Rx_PD_SIZEOF(a),chan=wlan_le32_to_cpu(r->rx_info);
    if (off<base || off+len!=p->data_len || len<=sizeof(wlan_mgmt_pkt) ||
        ((chan&RXPD_CHAN_MASK)>>5)!=s->peer.channel ||
        (chan&15)!=(s->peer.channel==6 ? BAND_2GHZ : BAND_5GHZ)) return 0;
    __atomic_fetch_or(&s->home,OrchardHomePacket,__ATOMIC_RELEASE);
    if (off<base+sizeof(rxpd_extra_info) ||
        r->flags!=(RXPD_FLAG_EXTRA_HEADER|RXPD_FLAG_RADIOTAP_HEADER_EXTRA)) {
#ifdef ORCHARD_RX_EVIDENCE
        orchard_home_rejection(s,a,(const wlan_mgmt_pkt *)(p->pbuf+p->data_offset+off),len,
                               OrchardHomeNoRadio);
#endif
        return 0;
    }
    const t_u8 *raw=p->pbuf+p->data_offset;
    const wlan_mgmt_pkt *f=(const wlan_mgmt_pkt *)(raw+off);
    orchard_peer_binding candidate=s->peer;
    __builtin_memcpy(candidate.remote,f->wlan_header.addr2,6);
    if (!orchard_neighbor(a,&candidate) ||
        !__builtin_memcmp(candidate.remote,s->registration.bssid,6) ||
        raw[base+__builtin_offsetof(rxpd_extra_info,plcp_crc_failed)] ||
        !orchard_aw_action(f,len,&candidate,raw[base+__builtin_offsetof(rxpd_extra_info,flags)])) {
#ifdef ORCHARD_RX_EVIDENCE
        orchard_home_rejection(s,a,f,len,OrchardHomeIntegrity);
#endif
        return 0;
    }
    __atomic_fetch_or(&s->home,OrchardHomeApple,__ATOMIC_RELEASE);
#ifdef ORCHARD_PEER_EMBEDDED
    const unsigned body=orchard_follow_arrival(s,a,p,capacity,&candidate);
#else
    const unsigned body=orchard_aw_take(&s->pending,a,p,capacity,&candidate);
#endif
    if (body) {
        s->peer=candidate;
        __atomic_fetch_or(&s->home,OrchardHomeTimed,__ATOMIC_RELEASE);
    }
#ifdef ORCHARD_RX_EVIDENCE
    else {
        orchard_rx_stamp stamp={0};
        const unsigned tail=raw[base+__builtin_offsetof(rxpd_extra_info,flags)]==0x50 ? 4 : 0;
        if (!orchard_aw_stamp(r,raw+base,candidate.channel,len-sizeof(*f)-tail,&stamp)) {
            t_u32 reason=OrchardHomeNoStamp;
#ifdef ORCHARD_RX_QUALITY
            reason|=orchard_aw_time_failure(raw+base);
#endif
            __atomic_fetch_or(&s->home,reason,__ATOMIC_RELEASE);
        }
    }
#endif
    return body;
}

/* Before MLAN strips the RX descriptor. No clock reads, allocations,
 * waiting, IOCTLs, data delivery, or references to a returned buffer. */
static inline void orchard_predict_receive(mlan_adapter *a,const mlan_buffer *packet)
{
    if (!a || !packet || packet->bss_index!=1 || a->mlan_rx_processing!=MTRUE ||
        a->rx_buf_size!=MLAN_RX_DATA_BUF_SIZE_4K ||
        packet->total_pcie_buf_len!=a->rx_buf_size+DMA_ALIGNMENT+MLAN_RX_HEADER_LEN) return;
    orchard_probe *p=__atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE);
    if (!p || !orchard_predict_move(&p->prediction,OrchardPredictListening,
                                     OrchardPredictOwned)) return;
    orchard_prediction *s=&p->prediction;
    t_u32 state=OrchardPredictRetired;
    if (s->count<2 && orchard_predict_route(a,p,1) &&
        __atomic_load_n(&s->filter.phase,__ATOMIC_ACQUIRE)==OrchardActionOpen &&
        s->filter.probe==p->token && !a->priv[1]->mgmt_frame_passthru_mask) {
        unsigned body=0;
        if (packet->orchard_action_probe==s->filter.probe && packet->orchard_action_window==s->count+1)
            body=orchard_home_unbound(a,p) ? orchard_home_arrival(s,a,packet) :
#ifdef ORCHARD_PEER_EMBEDDED
                orchard_follow_arrival(s,a,packet,packet->total_pcie_buf_len,&s->peer);
#else
                orchard_aw_take(&s->pending,a,packet,packet->total_pcie_buf_len,&s->peer);
#endif
        if (body && s->count==1) orchard_predict_copy(&s->management,packet,body);
        if (orchard_predict_route(a,p,!body))
            state=body ? OrchardPredictReceived : OrchardPredictListening;
    }
    orchard_predict_publish(s,state);
}

static inline int orchard_predict_confirm_evidence(mlan_adapter *a,orchard_probe *p,
                                    const orchard_rx_latch *first,const orchard_rx_latch *second)
{
    orchard_prediction *s=&p->prediction;
#ifdef ORCHARD_PEER_FOLLOW
    const orchard_rx_stamp receipt=s->pending.stamp;
#endif
    if (s->count>=2 || !first || !second || first->device_ns<=s->device_ns ||
        (s->count && (s->device_period!=first->period_ns ||
                      s->clock_generation!=first->clock_generation)) ||
        (s->count && first->first_us<=s->samples[0].confirmed) || !orchard_predict_current(a,p) ||
        !orchard_aw_confirm(&s->samples[s->count],&s->pending,a,&s->peer,first,second,s->ppm) ||
        !orchard_predict_mark(a,p)) return orchard_predict_publish(s,OrchardPredictRetired);
    s->device_ns=second->device_ns;
    s->device_period=second->period_ns;
    s->clock_generation=second->clock_generation;
#ifdef ORCHARD_PEER_FOLLOW
    if (s->measure) orchard_follow_sample(s,receipt);
#endif
    ++s->count;
    __atomic_store_n(&s->filter.window,s->count==1 ? 2 : 0,__ATOMIC_RELEASE);
    if (s->count==2) s->confirmed_ns=s->last_ns;
    const unsigned next=s->bracketed ? OrchardPredictLead : OrchardPredictListening;
    return orchard_predict_publish(s,s->count==1 ? next : OrchardPredictClosing);
}

static inline int orchard_predict_confirm_owned(mlan_adapter *a,orchard_probe *p,
                                    const orchard_rx_latch *first,const orchard_rx_latch *second)
{
    if (p->prediction.cross_serial || p->prediction.bracketed)
        return orchard_predict_publish(&p->prediction,OrchardPredictRetired);
    return orchard_predict_confirm_evidence(a,p,first,second);
}

/* Select worker-owned bracketing before the action filter opens. There
 * must never be an earlier Listening interval for the same window. */
static inline int orchard_predict_bracket(mlan_adapter *a,t_ptr token)
{
    if (!a || !token || token>(t_ptr)-9 || a->mlan_processing || a->mlan_rx_processing ||
        !orchard_clock_idle(a)) return 0;
    orchard_probe *p=__atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE);
    if (!p || p->token!=token || !orchard_worker_pair(p,a)) return 0;
    orchard_prediction *s=&p->prediction;
    if (!orchard_predict_move(s,OrchardPredictOpening,OrchardPredictOwned)) return 0;
    const int ok=!s->bracketed && !s->filter.probe && !s->count && !s->cross_serial;
    if (ok) s->bracketed=MTRUE;
    return orchard_predict_publish(s,OrchardPredictOpening) && ok;
}

/* The station owner supplies two independent receipt envelopes only
 * after releasing RX storage. The trailing command is issued later by
 * MLAN, never from this handoff. */
static inline int orchard_predict_witness(mlan_adapter *a,t_ptr token,unsigned window,
                                const orchard_cross_event *x,const orchard_cross_event *y)
{
    if (!a || !token || !window || window>2 || !x || !y ||
        a->mlan_processing || a->mlan_rx_processing) return 0;
    orchard_probe *p=__atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE);
    if (!p || p->token!=token) return 0;
    orchard_prediction *s=&p->prediction;
#ifdef ORCHARD_PEER_LATCH
    // Firmware measurements have an exclusive source. Do not borrow
    // Received while a reply can still be completing on the main worker.
    if (__atomic_load_n(&s->target.phase,__ATOMIC_ACQUIRE)!=OrchardPredictReceived ||
        s->measure) return 0;
#endif
    if (!orchard_predict_move(s,OrchardPredictReceived,OrchardPredictOwned)) return 0;
    if (!s->bracketed || window!=s->count+1u) {
        (void)orchard_predict_publish(s,OrchardPredictReceived);
        return 0;
    }
    if (!orchard_predict_mark(a,p) || !orchard_witness_ready(s,window,x,y,s->last_ns))
        return orchard_predict_publish(s,OrchardPredictRetired);
    s->witnesses[0]=*x;
    s->witnesses[1]=*y;
    return orchard_predict_publish(s,OrchardPredictTrail);
}

static inline int orchard_predict_cross_owned(mlan_adapter *a,orchard_probe *p,orchard_clock_pair *pair,
                               const orchard_cross_event *x,const orchard_cross_event *y,t_u32 inside_main)
{
    orchard_prediction *s=&p->prediction;
    const t_u64 after=s->count ? s->cross_after : s->registration.sampled_ns;
    orchard_rx_latch l,r;
    if (!p->token || p->token>(t_ptr)-9 || s->count>=2 || !after ||
        !!inside_main!=!!s->bracketed || (inside_main && pair!=&s->anchors[s->count]) ||
        !!s->count!=!!s->cross_serial || x->serial<=s->cross_serial ||
        pair->sequence!=p->token+3u+2u*s->count || pair->issued!=2 ||
        pair->io[0].sample.before_ns<=after || !orchard_predict_mark(a,p) ||
        pair->io[1].sample.after_ns>s->last_ns ||
        !orchard_cross_consume(a,&s->peer,pair,x,y,s->ppm,&l,&r,inside_main))
        return orchard_predict_publish(s,OrchardPredictRetired);
    s->cross_serial=y->serial;
    s->cross_after=pair->io[1].sample.after_ns;
    return orchard_predict_confirm_evidence(a,p,&l,&r);
}

/* A worker holding two independently witnessed station receipts may
 * resolve one window between dispatches. Never mix these measurements
 * with precomputed latches or consume the pair reserved for projection. */
static inline int orchard_predict_cross(mlan_adapter *a,orchard_clock_pair *pair,
                               const orchard_cross_event *x,const orchard_cross_event *y)
{
    if (!a || !pair || !x || !y || a->mlan_processing || a->mlan_rx_processing ||
        !orchard_clock_idle(a)) return 0;
    orchard_probe *p=__atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE);
    if (!p || pair==&p->prediction.calibration || pair==&p->prediction.anchors[0] ||
        pair==&p->prediction.anchors[1] ||
        !orchard_predict_move(&p->prediction,OrchardPredictReceived,OrchardPredictOwned)) return 0;
    return orchard_predict_cross_owned(a,p,pair,x,y,MFALSE);
}

/* Between dispatches, after the captured buffer has been returned. */
static inline int orchard_predict_confirm(mlan_adapter *a,const orchard_rx_latch *first,
                                          const orchard_rx_latch *second)
{
    if (!a || a->mlan_processing || a->mlan_rx_processing) return 0;
    orchard_probe *p=__atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE);
    if (!p || !orchard_predict_move(&p->prediction,OrchardPredictReceived,
                                     OrchardPredictOwned)) return 0;
    return orchard_predict_confirm_owned(a,p,first,second);
}

#ifdef ORCHARD_SINGLE_VISIT
/* Only a completed desktop observation can use the shorter interval.
 * Precomputed samples and station timestamp classes are not witnesses. */
static inline int orchard_aw_short_witnessed(const orchard_prediction *s,t_u32 inside_main)
{
    const unsigned flags=OrchardHomeQueued|OrchardHomeOpened|OrchardHomePacket|
                         OrchardHomeApple|OrchardHomeTimed;
    return inside_main && s->bracketed && s->count==2 && s->cross_serial && s->cross_after &&
        s->anchors[0].consumed && s->anchors[1].consumed &&
        (__atomic_load_n(&s->home,__ATOMIC_ACQUIRE)&flags)==flags &&
        __atomic_load_n(&s->filter.phase,__ATOMIC_ACQUIRE)==OrchardActionReleased;
}
#endif

/* A ready, separate station TSF pair must postdate the last confirmation.
 * Nothing here starts a command. Discarding the prediction must not free a
 * command object still owned by the transport. */
static inline int orchard_predict_project_owned(mlan_adapter *a,orchard_probe *p,
                                                 orchard_clock_pair *pair,t_u32 inside_main)
{
    orchard_prediction *s=&p->prediction;
    orchard_aw_grant *g=&s->target.grant;
    if (s->count!=2 || !s->confirmed_ns || s->confirmed_ns>s->last_ns ||
        (inside_main && pair!=&s->calibration) ||
        pair->issued!=2 || pair->adapter!=a || !pair->sequence ||
        pair->sequence==(t_ptr)-1 || pair->sequence<=p->token+2 ||
        (s->cross_serial && (p->token>(t_ptr)-9 || pair->sequence!=p->token+7)) ||
        pair->io[0].sample.token!=pair->sequence || pair->io[1].sample.token!=pair->sequence+1 ||
        pair->io[0].sample.before_ns<s->confirmed_ns || !orchard_predict_current(a,p) ||
#ifdef ORCHARD_SINGLE_VISIT
        (s->samples[0].timing.counter/4==s->samples[1].timing.counter/4 &&
         !orchard_aw_short_witnessed(s,inside_main)) ||
#endif
        !orchard_aw_project_on(pair,a->priv[0],&s->peer,&s->samples[0],&s->samples[1],
                               s->ppm,s->worst_ns,g,inside_main) ||
        !orchard_predict_mark(a,p) || s->last_ns<pair->io[1].sample.after_ns ||
        !orchard_home_usable(a,&s->peer,&g->slot) || s->last_ns>g->slot.end_ns-s->worst_ns ||
        g->slot.end_ns-s->worst_ns-s->registration.requested_ns>=100000000)
        return orchard_predict_publish(s,OrchardPredictRetired);
    const t_u64 measured=s->last_ns,opening=g->slot.start_ns,latest=g->slot.end_ns-s->worst_ns;
    if (!orchard_predict_publish(s,OrchardPredictWaiting)) return 0;
    /* A quiet station may get no interrupt after calibration. Request
     * one main-loop turn, never permission to advance or transmit. */
    if (s->wake) s->wake(s->wake_context,p->token,measured,opening,latest);
    return 1;
}

static inline int orchard_predict_project(mlan_adapter *a,orchard_clock_pair *pair)
{
    if (!a || !pair || a->mlan_rx_processing || !orchard_clock_idle(a)) return 0;
    orchard_probe *p=__atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE);
    if (!p || !orchard_predict_move(&p->prediction,OrchardPredictMeasured,
                                     OrchardPredictOwned)) return 0;
    return orchard_predict_project_owned(a,p,pair,MFALSE);
}

/* An independent local transition normally precedes the remote opening
 * guard. Observe at most once per early main dispatch, bracketing the
 * actual read on the same continuous clock as the prediction. No GET,
 * control update or queue grant is permitted by this observation. */
static inline int orchard_predict_boundary(mlan_adapter *a,orchard_probe *p)
{
    orchard_prediction *s=&p->prediction;
    orchard_phase_io *io=&s->local;
    orchard_boundary *edge=&io->proof.boundary;
    const orchard_aw_grant *g=&s->target.grant;
    if (!io->read_local) return !edge->generation;
    const t_u64 before=s->last_ns;
    if (s->calibration.consumed && before==s->calibration.io[1].sample.after_ns)
        return !edge->generation;
    orchard_local_tick tick={0};
    return !io->retired && !io->proof.target && s->calibration.consumed &&
        s->calibration.io[1].sample.after_ns<before &&
        io->read_local(io->context,&tick) && orchard_predict_mark(a,p) &&
        s->last_ns<g->slot.start_ns && tick.policy==s->policy &&
        orchard_aw_same_peer(&g->peer,&tick.binding) &&
        !__builtin_memcmp(tick.master,g->master,6) &&
        orchard_boundary_read(edge,tick.generation,tick.ordinal,tick.policy,before,s->last_ns);
}

/* Called under the real main token after events. Early means wait for a
 * separate dispatch, not spin or grant time. This only binds a target for
 * policy controls. A local owner must independently supply its own window. */
static inline int orchard_predict_step(mlan_adapter *a)
{
    if (!a || a->mlan_processing!=MTRUE) return 0;
    orchard_probe *p=__atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE);
    if (!p || !orchard_predict_move(&p->prediction,OrchardPredictWaiting,
                                     OrchardPredictOwned)) return 0;
    orchard_prediction *s=&p->prediction;
    const orchard_aw_grant *g=&s->target.grant;
    t_u8 cc[2]={s->country[0],s->country[1]};
    if (!orchard_predict_mark(a,p) || !orchard_change_station(a,p,g,cc) ||
        s->last_ns>g->slot.end_ns-s->worst_ns)
        return orchard_predict_publish(s,OrchardPredictRetired);
    if (s->last_ns<g->slot.start_ns) {
        if (!orchard_predict_boundary(a,p)) return orchard_predict_publish(s,OrchardPredictRetired);
        orchard_predict_publish(s,OrchardPredictWaiting);
        return 0;
    }
    const orchard_boundary *edge=&s->local.proof.boundary;
    if (edge->generation && (!s->local.read_local || !edge->upper_ns ||
        (t_u16)edge->ordinal!=s->samples[1].timing.counter))
        return orchard_predict_publish(s,OrchardPredictRetired);
    if (!orchard_commands_drained(a,MTRUE)) {
        orchard_predict_publish(s,OrchardPredictWaiting);
        return 0;
    }
    if (!orchard_worker_target_since(a,g,s->last_ns))
        return orchard_predict_publish(s,OrchardPredictRetired);
    if (orchard_predict_publish(s,OrchardPredictArmed)) {
#ifdef ORCHARD_PEER_FOLLOW
        if (s->measure && s->follow.resume) {
            if (orchard_follow_apply(a,p)) {
                orchard_follow_note(&s->follow,OrchardSawControls);
                return 1;
            }
            orchard_follow_stop(&s->follow);
            orchard_predict_move(s,OrchardPredictArmed,OrchardPredictRetired);
        } else
#endif
        return 1;
    }
    orchard_change_cancel(&p->change,&p->publication);
    orchard_aw_revoke(&a->orchard_aw);
    return 0;
}
