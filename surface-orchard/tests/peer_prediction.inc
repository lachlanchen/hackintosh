// SPDX-License-Identifier: GPL-2.0-only
// Synthetic card replies and independent local receipts only.
// Nothing is delivered to an Apple interface.
#include "PeerPrediction.h"

extern void peer_handoff_begin(orchard_probe *,orchard_probe *,t_u64);
#ifdef ORCHARD_PEER_STANDBY
extern void peer_handoff_park(orchard_probe *,orchard_probe *,const orchard_secondary *,void *,t_u64,int);
#ifdef ORCHARD_PEER_DEMAND
extern void peer_handoff_demand(t_u64);
#ifdef ORCHARD_PEER_INTENT
extern void peer_handoff_name(t_u64);
#endif
#endif
extern void peer_handoff_private(const t_u8 *);
#endif
extern void peer_handoff_create(t_u64);
extern void peer_handoff_observe(t_u64,const orchard_peer_binding *,int,const t_u64 *,int);
extern void peer_handoff_clock_checks(void);
extern void peer_handoff_receipts(t_u64,unsigned,const orchard_cross_event *,const orchard_cross_event *);
extern void peer_handoff_confirm(t_u64,unsigned,const orchard_rx_latch *,const orchard_rx_latch *);
extern void peer_handoff_management(t_u64,int,const t_u8 *);
#ifdef ORCHARD_PEER_FOLLOW
extern void peer_handoff_oscillator(const t_u64 *);
extern t_u64 peer_follow_due(unsigned,unsigned);
extern void peer_follow_turn(void);
extern void peer_follow_enable(t_u64 stamp,int valid);
#endif
extern void peer_handoff_offer(t_u64,const orchard_sync_request *);
extern void peer_handoff_finish(t_u64);
extern void peer_handoff_read(t_u64,const orchard_sync_request *);
extern void peer_handoff_replace(t_u64,unsigned);
extern void peer_handoff_stop(t_u64,unsigned,unsigned);
extern void peer_window_sample(void *,t_ptr,t_u64,t_u64,t_u64);
extern unsigned peer_early_trace(void *,t_u64,t_u64 *);
static unsigned wake_checks;

static void predict_wake(void *context,t_ptr token,t_u64 measured,t_u64 opening,t_u64 latest)
{
    assert(context==&adapter && measured==now && opening>measured && latest>=opening);
    assert(!locked && adapter.mlan_processing && !wake_checks);
    ++wake_checks;
    peer_window_sample(adapter.orchard_probe_slot,token,measured,opening,latest);
}

void peer_action_disconnect(void)
{
    orchard_aw_disconnected(&adapter.orchard_aw);
}

static void prediction_commands(void)
{
    adapter.callbacks.moal_map_memory=map_cmd;
    adapter.callbacks.moal_unmap_memory=unmap_cmd;
    adapter.callbacks.moal_write_reg=register_sink;
    adapter.callbacks.moal_get_boot_ktime=continuous;
    adapter.priv[1]->ops=station.ops;
}

static void predict_join(orchard_probe *first,orchard_probe *second,unsigned index,int handoff,int changed,int late)
{
    prediction_commands();
    __builtin_memset(first,0,sizeof(*first));
    __builtin_memset(second,0,sizeof(*second));
#ifndef ORCHARD_PEER_DEMAND
    assert(!late);
#endif
#ifdef ORCHARD_PEER_STANDBY
    assert(!(changed || late) || (handoff && (index&2)));
    if (handoff && (index&2)) {
        startup_before_join(index&1);
        assert(!station.media_connected && !station.port_open && !startup.cancelled);
        peer_handoff_park(first,second,&startup,&adapter,now,late);
        assert(!writes && !probe && !readback && !station.media_connected);
        if (changed) {
            station.curr_addr[0]=2;
            station.curr_addr[3]^=0x40;
            assert(__builtin_memcmp(station.curr_addr,startup.local,6));
            peer_handoff_private(station.curr_addr);
        }
        startup_confirm_join();
    } else
#else
    assert(!changed);
#endif
    startup_for_join(index&1);
    adapter.data_sent=MTRUE;
    for (unsigned i=0;i<2;++i) {
        probe=i ? second : first;
        assert(orchard_host_probe_bind(probe));
        const t_ptr token=30000+14*index;
#ifdef ORCHARD_PEER_LATE
        if (!i && late) {
            reset_home_fixture();
            orchard_home_joined(&station);
#ifdef ORCHARD_PEER_JOIN
            orchard_host_connect_event(&adapter,station.curr_bss_params.bss_descriptor.channel,token);
#endif
            orchard_desktop_join candidate={0};
            assert(orchard_desktop_note(&candidate,first,&adapter,token,now,changed ? station.curr_addr : NULL));
            now+=88000000000ULL;
            assert(!adapter.orchard_probe_slot && !first->armed && !first->family_ns);
            assert(orchard_desktop_arm(&candidate,first,&adapter,token,now,now));
        } else
#endif
#ifdef ORCHARD_PEER_STATION
        if (!i && changed) assert(orchard_host_probe_after_set(first,&adapter,token,station.curr_addr));
        else
#endif
        if (!i) assert(orchard_host_probe_arm(first,&adapter,token));
        else if (handoff) peer_handoff_begin(first,second,now);
        else assert(orchard_host_probe_renew(second,first,&adapter,token,now));
        readback=&probe->reads;
        writes=0;
#ifdef ORCHARD_PEER_DEMAND
        if (late && !i) {
            assert(first->held_token==token && !first->requested_ns && first->held_ns);
            for (unsigned idle=0;idle<88;++idle) {
                now+=1000000000ULL;
                assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS);
                assert(!writes && !first->reads.issued && !first->requested_ns && !first->box.cancelled);
            }
#ifdef ORCHARD_PEER_INTENT
            peer_handoff_name(now);
            for (unsigned idle=0;idle<64;++idle) {
                now+=32000000;
                assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS);
                assert(!writes && !first->reads.issued && !first->requested_ns &&
                       !first->box.cancelled && first->family_ns==~(t_u64)0);
            }
#endif
            const t_u64 stamp=now;
            peer_handoff_demand(stamp);
            assert(!writes && !first->reads.issued && !first->requested_ns);
            now+=10000;
            assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS);
            assert(first->requested_ns==stamp && first->reads.issued==1);
        } else
#endif
        assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS);
        for (unsigned j=0;j<3;++j) {
            identity_response(j&1,Matching);
            mlan_process_pcie_interrupt_cb(&adapter,RX_CMD_RESP);
        }
        orchard_peer_registration port={0};
        assert(orchard_host_probe_read(probe,&adapter,token+i*3,now,&port));
        assert(orchard_clock_idle(&adapter));
        now+=100000;
    }
    assert(orchard_worker_pair(second,&adapter));
    if (changed) {
        assert(__builtin_memcmp(first->result.local[0],startup.original[0],6));
        assert(!__builtin_memcmp(second->result.local[0],station.curr_addr,6));
        assert(!__builtin_memcmp(second->result.local[1],startup.local,6));
    }
    if (handoff) peer_handoff_create(now);
    probe=NULL;
    readback=NULL;
    adapter.data_sent=MFALSE;
}

static void predict_identity(orchard_probe *first,orchard_probe *second,unsigned index,int handoff)
{
    predict_join(first,second,index,handoff,0,0);
}

enum { CorruptAction=1, ShortBuffer, FilterBusy, WrongWindow, WrongProbe, MissingFCS, BrokenFCS };
#ifdef ORCHARD_RX_EVIDENCE
enum { HomeUnrelated=BrokenFCS+1, HomeMissingInfo, HomeNoFlags, HomeBadTime,
#ifdef ORCHARD_RX_QUALITY
       HomeNoAccuracy, HomeOutOfBounds, HomeBadPosition, HomeLast=HomeBadPosition,
#else
       HomeLast=HomeBadTime,
#endif
       HomeReceipt=255 };
#else
enum { HomeLast=BrokenFCS, HomeReceipt=31 };
#endif

static int binding_clock;

static void predict_packet(const orchard_peer_binding *link,const t_u8 fields[77],
                           t_u64 device,unsigned nanos,int narrow,unsigned fault)
{
    const unsigned before=ingress.released;
    const unsigned delivered=ingress.received;
    adapter.callbacks.moal_map_memory=rx_map;
    adapter.callbacks.moal_write_reg=rx_write;
    adapter.priv[1]->ops.process_rx_packet=wlan_ops_sta_process_rx_packet;
    mlan_buffer *p=card.rx_buf_list[ingress.progressed%RingSize];
    t_u8 *hdr=rx_device_bytes(p);
    __builtin_memset(hdr,0,RxBytes);
    t_u8 *raw=hdr+PCIE_INTF_HEADER_LEN;
    unsigned bytes=action_frame(raw,RxBytes-PCIE_INTF_HEADER_LEN,link,fields,device,nanos);
#ifdef ORCHARD_PEER_EMBEDDED
    if (embedded_length) bytes=embedded_action(raw,bytes,embedded_length);
#endif
    if (binding_clock && !fault) {
        RxPD *r=(RxPD *)raw;
        wlan_mgmt_pkt *f=(wlan_mgmt_pkt *)(raw+r->rx_pkt_offset);
        assert(!__builtin_memcmp(fields+24,link->remote,6) &&
               bytes+43<=RxBytes-PCIE_INTF_HEADER_LEN);
        t_u8 *v=raw+bytes;
        __builtin_memset(v,0,43);
        v[0]=24; v[1]=40;
        __builtin_memcpy(v+3,link->remote,6);
        __builtin_memcpy(v+9,link->remote,6);
        v[15]=v[39]=9;
        v[23]=v[27]=4;
        r->rx_pkt_length+=43;
        f->frm_len+=43;
        bytes+=43;
    }
    if (fields[46]==128) {
        const int last=fields[32]==3;
        ((RxPD *)raw)->rx_rate=last ? 12 : 5;
        t_u8 *extra=raw+Rx_PD_SIZEOF((&adapter));
        t_u8 *stamp=extra+__builtin_offsetof(rxpd_extra_info,timestamp);
        store16(extra+__builtin_offsetof(rxpd_extra_info,channel_flags),0x140);
        // SYNTHETIC: first frame at PLCP start, second at PPDU end.
        // At 54 Mbps count the DATA symbols including service, tail and FCS.
        const RxPD *r=(RxPD *)raw;
        const wlan_mgmt_pkt *f=(const wlan_mgmt_pkt *)(raw+r->rx_pkt_offset);
        const unsigned symbols=(16+8*(24+f->frm_len+4)+6+215)/216;
        const t_u64 at=last ? device+symbols*4000 : device-20000;
        const t_u64 tick=nanos ? at : at/1000;
        __builtin_memcpy(stamp,&tick,8);
        stamp[10]|=last ? 0x20 : 0x10;
    }
    if (narrow) {
        t_u8 *stamp=raw+Rx_PD_SIZEOF((&adapter))+__builtin_offsetof(rxpd_extra_info,timestamp);
        __builtin_memset(stamp+4,0,4);
        stamp[11]=3;
    }
    if (fault==CorruptAction) raw[bytes-77-16]^=1;
    if (fields[46]==128 || fault==BrokenFCS)
        bytes=keep_fcs(raw,RxBytes-PCIE_INTF_HEADER_LEN,bytes);
    if (fault==BrokenFCS) raw[bytes-1]^=1;
    if (fault==MissingFCS) raw[Rx_PD_SIZEOF((&adapter))+__builtin_offsetof(rxpd_extra_info,flags)]=0;
#ifdef ORCHARD_RX_EVIDENCE
    if (fault==HomeUnrelated || fault==HomeNoFlags)
        ((RxPD *)raw)->flags=RXPD_FLAG_EXTRA_HEADER;
    if (fault==HomeUnrelated) raw[bytes-77-16]^=1;
    if (fault==HomeMissingInfo) {
        RxPD *r=(RxPD *)raw;
        const unsigned offset=Rx_PD_SIZEOF((&adapter));
        assert(r->rx_pkt_offset==offset+sizeof(rxpd_extra_info));
        __builtin_memmove(raw+offset,raw+r->rx_pkt_offset,r->rx_pkt_length);
        r->rx_pkt_offset=offset;
        r->flags=0;
        bytes-=sizeof(rxpd_extra_info);
    }
    if (fault==HomeBadTime)
        raw[Rx_PD_SIZEOF((&adapter))+__builtin_offsetof(rxpd_extra_info,timestamp)+10]=0xff;
#ifdef ORCHARD_RX_QUALITY
    t_u8 *clock=raw+Rx_PD_SIZEOF((&adapter))+__builtin_offsetof(rxpd_extra_info,timestamp);
    if (fault==HomeNoAccuracy) __builtin_memset(clock,0,12);
    if (fault==HomeOutOfBounds) __builtin_memset(clock,0,8);
    if (fault==HomeBadPosition) {
        clock[10]=0x12;
        ((RxPD *)raw)->rx_rate=0;
    }
#endif
#endif
    store16(hdr,bytes+PCIE_INTF_HEADER_LEN);
    store16(hdr+2,MLAN_TYPE_DATA);
    orchard_probe *owner=adapter.orchard_probe_slot;
    orchard_prediction *s=&owner->prediction;
    p->orchard_action_probe=~(t_ptr)0;
    p->orchard_action_window=~(t_u32)0;
    if (fault==FilterBusy) s->filter.phase=orchard_action_state(OrchardActionInspect,OrchardActionSent);
    if (fault==WrongWindow) s->filter.window=2-s->count;
    queue_buffer(p);
    if (fault==FilterBusy || s->target.phase!=OrchardPredictListening) {
        assert(!p->orchard_action_probe && !p->orchard_action_window);
        if (fault==FilterBusy) s->filter.phase=OrchardActionOpen;
    } else {
        assert(p->orchard_action_probe==owner->token && p->orchard_action_window==s->filter.window);
        if (fault==WrongWindow) s->filter.window=s->count+1;
    }
    if (fault==WrongProbe) p->orchard_action_probe^=1;
    if (fault==ShortBuffer) --p->total_pcie_buf_len;
    t_u8 n=1;
    assert(mlan_rx_process(&adapter,&n)==MLAN_STATUS_SUCCESS && n==1);
    assert(!ingress.detached && ingress.spare==p && ingress.released==before+1);
    assert(ingress.received==delivered && !ingress.sampled && !adapter.rx_pkts_queued);
    for (unsigned i=0;i<Storage;++i) assert(p->pbuf[i]==0xdd);
}

static void predict_main(void)
{
    assert(!adapter.data_sent && !adapter.mlan_processing);
    adapter.data_sent=MTRUE;
    assert(mlan_main_process(&adapter)==MLAN_STATUS_SUCCESS);
    assert(adapter.data_sent && !adapter.mlan_processing && !locked);
    adapter.data_sent=MFALSE;
}

#include "peer_egress.inc"
#include "peer_dispatch.inc"
#include "peer_delivery.inc"
#include "peer_action.inc"
#include "peer_boundary.inc"

static orchard_local_tick active_tick;
static unsigned local_accepted,local_refused,local_fault,local_aligned,align_fault,boundary_fault,watch_round;
static t_u64 aligned_at;
static int read_ordinal(void *context,orchard_local_tick *out)
{
    assert(!locked && adapter.mlan_processing && context==&active_tick);
    *out=active_tick;
    if (aligned_at) {
        out->policy=adapter.orchard_aw.policy;
        if (now>=aligned_at) out->ordinal+=1+(now-aligned_at)/16384000;
        if (boundary_fault==6 && now>=aligned_at) ++out->policy;
    }
    return 1;
}

#include "peer_announcement.inc"
#include "peer_window_end.inc"
#include "peer_window_watch.inc"

static void measure_local(orchard_probe *p,const orchard_local_tick *start)
{
    orchard_prediction *s=&p->prediction;
    orchard_phase_io *io=&s->local;
    orchard_clock_pair *q=&io->clocks;
    const int before=completions;
    assert(s->target.phase==OrchardPredictArmed && !s->clock_active && !q->issued);
    assert(!adapter.orchard_aw.local.revision && !timed && !pair && !pending);
    if (!aligned_at) active_tick=*start;
    if (!binding_clock) {
        io->read_local=read_ordinal;
        io->context=&active_tick;
    }
    timed=p;
    for (unsigned j=0;j<2;++j) {
        writes=0;
        now+=1000;
        predict_main();
        assert(!io->retired && s->clock_active==7+j && q->issued==1+j);
        assert(io->proof.marks==2*j+1 && writes==6 && mapped && timer);
        orchard_clock_io *op=&q->io[j];
        assert(q->sequence==s->calibration.sequence+2 && op->sample.token==q->sequence+j);
        assert(op->sample.request==&op->request && node.pioctl_buf==&op->request);
        predict_main();
        assert(s->clock_active==7+j && writes==6);
        const unsigned fault=local_fault && (local_fault-1)/7==j ? 1+(local_fault-1)%7 : 0;
        if (fault==1) orchard_aw_disconnected(&adapter.orchard_aw);
        if (fault==2) ++active_tick.ordinal;
        if (fault==3) ++active_tick.generation;
        if (fault==4) io->read_local=NULL;
        clock_response(op->sample.before_ns/1000,
                       fault==5 ? Late : fault==6 ? Failed : fault==7 ? Tag : Valid);
        adapter.cmd_sent=MFALSE;
        adapter.data_sent=MTRUE;
        mlan_process_pcie_interrupt_cb(&adapter,RX_CMD_RESP);
        assert(adapter.data_sent && !adapter.mlan_processing);
        adapter.data_sent=MFALSE;
        if (j && watch_round) {
            assert(q->consumed && !q->discard && completions==before+2 && !s->clock_active);
            watch_addresses(p);
            timed=NULL;
            return;
        }
        assert(!locked && !mapped && !timer && writes==8 && completions==before+1+(int)j);
        if (fault) {
            assert(!s->clock_active && q->discard && !op->sample.request && !op->sample.result);
            assert(!q->consumed && !adapter.orchard_aw.local.revision && !p->publication.state);
            assert(orchard_host_clock_return(p,&adapter,&op->request,MLAN_STATUS_SUCCESS)==ORCHARD_STALE);
            timed=NULL;
            ++now;
            predict_main();
            assert(writes==8 && orchard_clock_idle(&adapter) && !s->clock_active && q->issued==j+1);
            ++local_refused;
            return;
        }
        assert(!io->retired && io->proof.marks==2*j+2 && !s->clock_active);
        if (!j && !aligned_at) {
            now+=100000;
            predict_main();
            assert(!s->clock_active && writes==8 && q->issued==1 && !io->retired);
            now+=200000;
            ++active_tick.ordinal;
        }
    }
    timed=NULL;
    assert(q->consumed && !q->discard && orchard_clock_idle(&adapter));
#ifdef ORCHARD_PEER_FOLLOW
    if (s->measure) return;
#endif
    if (aligned_at) ++local_aligned;
    ++local_accepted;
}

static void predict_controls(orchard_probe *p,const orchard_clock_pair *prior,unsigned scenario,int replace)
{
    const orchard_aw_grant *g=&p->prediction.target.grant;
    orchard_home_slot usable={0};
    orchard_aw_state *a=&adapter.orchard_aw;
    assert(!orchard_aw_slot(&adapter,1,&g->peer,&usable));
    t_u8 schedule[OrchardSequenceBytes]={1};
    schedule[5]=16;
    schedule[6]=schedule[7]=3;
    schedule[9]=255;
    for (unsigned i=0;i<16;++i) {
        schedule[12+12*i]=1;
        schedule[16+12*i]=44;
        schedule[20+12*i]=0x12;
    }
    for (unsigned j=0;j<6;++j) {
        orchard_sync_request r=changing_request(g,j,schedule);
        peer_handoff_offer(now,&r);
        predict_main();
        assert(p->change.phase==OrchardChangeApplied);
        peer_handoff_finish(now);
        assert(p->change.phase==OrchardChangeIdle && !p->publication.state);
        assert(!orchard_aw_slot(&adapter,1,&g->peer,&usable));
    }
    /* Even a correct copy of the prediction cannot install a window. */
    orchard_local_aw local={.binding=g->peer,.revision=1,.policy=orchard_aw_policy(&adapter,&g->peer),
        .counter=124,.country={'U','S'},.open_ns=now+1000000,.close_ns=now+2000000};
    assert(local.policy && !a->local.revision);
    orchard_aw_grant copy=*g;
    assert(!orchard_aw_replace(&adapter,&copy,&local));
    ++copy.slot.end_ns;
    ++local.revision;
    assert(!orchard_aw_replace(&adapter,&copy,&local));
    // Independent local change of ordinal, bracketed by two more
    // station reads. The owner does not choose the usable endpoints.
    static orchard_clock_pair measurement;
    __builtin_memset(&measurement,0,sizeof(measurement));
    orchard_local_phase phase={0};
    orchard_local_tick tick={.binding=g->peer,.generation=78,.policy=local.policy,.ordinal=123};
    __builtin_memcpy(tick.master,g->master,6);
    const t_ptr seq=prior->sequence+2;
    assert(!pair && !timed && !pending);
    if (prior==&p->prediction.calibration) {
        measure_local(p,&tick);
        if (local_fault || watch_round) {
            peer_handoff_stop(now,6,0);
            predict_main();
            return;
        }
    } else {
        assert(orchard_phase_begin(&adapter,&phase,g,prior,&measurement,seq,2,100,&tick));
        const int previous=dispatch;
        dispatch=0;
        pair=&measurement;
        now+=1000;
        exchange(&pair->io[0],seq,now/1000,Valid);
        assert(orchard_phase_mark(&adapter,&phase,&tick));
        now+=300000;
        ++tick.ordinal;
        assert(orchard_phase_mark(&adapter,&phase,&tick));
        exchange(&pair->io[1],seq,now/1000,Valid);
        assert(orchard_phase_mark(&adapter,&phase,&tick));
        pair=NULL;
        dispatch=previous;
    }
    local=a->local;
    assert(local.revision==3 && local.counter==(aligned_at ? 4 : 124) && local.open_ns>now);
    if (aligned_at) {
        assert(local.open_ns>=aligned_at+4096000 && local.close_ns<=aligned_at+12288000);
        assert(p->prediction.local.proof.initial.ordinal==65540);
    }
    now=local.open_ns;
    predict_main();
    assert(orchard_aw_slot(&adapter,local.revision,&g->peer,&usable));
    assert(usable.start_ns==local.open_ns && usable.end_ns<=local.close_ns);
    assert(p->publication.state==OrchardReplyReady);
    if (aligned_at) announcement_worker(p,usable);
    for (unsigned j=0;j<6;++j) {
        orchard_sync_request reply={0};
        uint64_t ticket=0;
        assert(orchard_reply(&p->publication,&p->result,fields_sync[j],now,&ticket,&reply));
        assert(reply.key==fields_sync[j] && ticket);
        assert(orchard_reply(&p->publication,&p->result,fields_sync[j],now,&ticket,NULL));
        peer_handoff_read(now,&reply);
    }
    if (!scenario && !replace) {
        check_egress(p,g);
        check_dispatch(p,g);
        check_delivery(p,g);
    }
    if (replace) peer_handoff_replace(now,scenario);
    now=usable.end_ns-usable.worst_ns+1;
    predict_main();
    assert(!p->publication.state);
    peer_handoff_stop(now,6,6);
    predict_main();
}

enum predict_fault {
    Normal, Shared, WrappedNS, WrappedUS, InsideClock, InsideNext, LastInstant,
    BadPeer, BadBudget, DisconnectRX, WrongStamp,
    WrongPeriod, ResetRX, WidthRX,
    NoSecond, OldTime, CountryRX,
    CrossOrder, CrossSerial, CrossOld, CrossFuture, CrossGeneration, CrossSource, CrossMix, CrossUsed,
    AnchorLeadLate, AnchorCopied, AnchorWrongLink, AnchorReplayed, AnchorReversed, AnchorTooEarly,
    AnchorTooLate, AnchorClockJump, AnchorLostEra, AnchorTrailTag, AnchorTorn, AnchorOverlap,
    ClockGate, ClockOwner, ClockTag, ClockBad,
    ClockLate, ClockGone, ClockCancel, ClockStale, ClockToken, ClockStopped,
    DifferentMaster, SameCounter, WrongOwner,
    TokenSwap, PriorClock, PriorProbe, CrossReuse, AlreadyUsed, TooLate, Reverse, Disconnect, RejoinNow,
    PolicyMoved, CountryMoved, ChannelMoved, CancelledProbe, AddressMoved,
    InterruptedStart, InterruptedBind, StaleBind, NewPolicyBind, LostTimeBind,
    EndDuringAction, EndAfterAction, PredictEnd
};


static void predict_calibrate(orchard_probe *p,unsigned test,int started,int refused)
{
    const t_ptr token=p->original->token;
    orchard_prediction *s=&p->prediction;
    orchard_clock_pair *clocks=&s->calibration;
    assert(!timed && !pair && !pending && !s->clock_active && !clocks->issued);
    assert(!orchard_host_clock_arm(p,NULL,token));
    assert(!orchard_host_clock_arm(p,&adapter,token+1));
    assert(!orchard_host_clock_arm(p,&adapter,(t_ptr)-7));
    for (unsigned i=1;i<=5;++i) assert(!peer_gate_clock(p,i));
    if (!started) assert(peer_gate_clock(p,test==ClockGate ? 13 : 0)==(test!=ClockGate));
    assert(!peer_gate_clock(p,0) && s->target.phase==OrchardPredictReading);
    assert(!orchard_predict_project(&adapter,clocks));
    timed=p;
    now+=400000;
    writes=0;
    const int before=completions;
    if (test==ClockOwner) {
#ifdef ORCHARD_PEER_FUSION
        /* READY is rejected by the single-interface worker before our
         * drain point. FIRST represents a request still held by MLAN. */
        trial_owner.phase=ORCHARD_TSF_FIRST;
#else
        ++adapter.orchard_aw.policy;
#endif
    }
    advance_clock=test==InsideClock;
    predict_main();
#ifdef ORCHARD_PEER_FUSION
    if (test==ClockOwner) assert(trial_owner.phase==ORCHARD_TSF_FIRST);
    trial_owner.phase=0;
#endif
    if (test==ClockOwner || test==ClockGate) {
        assert(!writes && !clocks->issued && !s->clock_active);
        timed=NULL;
        return;
    }
    for (unsigned j=0;j<2;++j) {
        orchard_clock_io *op=&clocks->io[j];
        assert(writes==6 && !locked && mapped && timer && adapter.curr_cmd==&node);
        assert(s->clock_active==j+1 && clocks->issued==j+1 && !clocks->discard);
        const t_ptr base=token+(s->cross_serial ? 10 : 6);
        assert(clocks->sequence==base && op->sample.token==base+j);
        assert(op->sample.request==&op->request && node.pioctl_buf==&op->request);
        predict_main();
        assert(writes==6 && s->clock_active==j+1 && !peer_gate_clock(p,0));
        enum fault reply=Valid;
        if (!j && test==ClockTag) reply=Tag;
        if (!j && test==ClockGone) orchard_aw_disconnected(&adapter.orchard_aw);
        if (!j && test==ClockCancel) orchard_host_probe_abort(p);
        if (j && test==ClockBad) reply=Failed;
        if (j && test==ClockLate) reply=Late;
        if (j && test==ClockStale) reply=Rejoin;
        if (j && test==ClockToken) ++op->request.reserved_1;
        if (j && test==ClockStopped) reply=Cancel;
        clock_response(op->sample.before_ns/1000,reply);
        adapter.cmd_sent=MFALSE;
        adapter.data_sent=MTRUE;
        mlan_process_pcie_interrupt_cb(&adapter,RX_CMD_RESP);
        assert(adapter.data_sent && !adapter.mlan_processing && !locked);
        adapter.data_sent=MFALSE;
        assert(completions==before+1+(int)j && !op->sample.request);
        if (s->target.phase==OrchardPredictRetired || j) break;
        if (advance_clock) assert(writes==6 && s->clock_active==2);
        else {
            assert(writes==8 && !s->clock_active && orchard_clock_idle(&adapter));
            assert(s->target.phase==OrchardPredictReading && clocks->issued==1);
            now+=400000;
            predict_main();
        }
    }
    advance_clock=0;
    timed=NULL;
    assert(writes==8 && !s->clock_active && orchard_clock_idle(&adapter));
    assert(!peer_gate_clock(p,0));
    for (unsigned j=0;j<2;++j)
        assert(orchard_host_clock_return(p,&adapter,&clocks->io[j].request,MLAN_STATUS_SUCCESS)==ORCHARD_STALE);
    if (refused) assert(test==InsideClock && !clocks->consumed && !clocks->discard && clocks->issued==2);
    else if (test<=LastInstant) assert(clocks->consumed && !clocks->discard && clocks->issued==2);
    else assert(clocks->discard && !clocks->consumed);
}

static unsigned clock_scenario,clock_read;
static mlan_status predict_clock(void *ctx,t_u64 *stamp)
{
    assert(ctx==&adapter);
    *stamp=now;
    ++clock_read;
    if (clock_read==(clock_scenario==InterruptedStart ? 1u : 2u)) {
        switch (clock_scenario) {
        case InterruptedStart:
        case InterruptedBind: orchard_aw_disconnected(&adapter.orchard_aw); break;
        case StaleBind: --*stamp; break;
        case NewPolicyBind: ++adapter.orchard_aw.policy; break;
        case LostTimeBind: return MLAN_STATUS_FAILURE;
        default: assert(0);
        }
    }
    return MLAN_STATUS_SUCCESS;
}

#ifdef ORCHARD_PEER_LATCH
/* The secondary BSS must run its own GET, dispatch and completion.
 * Neither the controller nor the arrival timestamp supplies this value. */
enum latch_fault { LatchOK, LatchTag, LatchShort, LatchDeclined, LatchLate, LatchZero, LatchRole,
    LatchToken, LatchLink, LatchOld, LatchSent, LatchType, LatchSize, LatchStatus,
    LatchFilled, LatchOverflow, LatchReversed, LatchFar, LatchOffset, LatchSerial, LatchGeneration,
    LatchEpoch, LatchPrecision, LatchBody, LatchMoved, LatchShift, LatchCount };

static void firmware_edge(orchard_probe *p,unsigned n,t_u64 us,enum latch_fault fault)
{
    orchard_prediction *s=&p->prediction;
    assert(n<OrchardLatchCount && s->count==n/2 && s->measure && !s->clock_active);
    orchard_peer_latch *edge=&s->edges[n];
    const unsigned phase=n%2 ? OrchardPredictReceived : OrchardPredictLead;
    assert(s->target.phase==phase && !edge->state && !timed && !pair && !pending);
    const t_u64 before_ns=now;
    const int before=completions;
    prediction_commands();
    writes=0;
    timed=p;
    predict_main();
    assert(writes==6 && timer && mapped && !locked && adapter.curr_cmd==&node);
    assert(node.priv==adapter.priv[1] && node.pioctl_buf==&edge->request);
    assert(HostCmd_GET_BSS_TYPE(load16(out+8))==MLAN_BSS_TYPE_WIFIDIRECT);
    assert(!HostCmd_GET_BSS_NO(load16(out+8)) && !load16(out+10));
    for (unsigned i=12;i<20;++i) assert(!out[i]);
    assert(s->clock_active==OrchardLatchBase+n && edge->state==OrchardLatchSent);
    assert(s->target.phase==phase && edge->before_ns==before_ns && !edge->us && !edge->after_ns);
    predict_main();
    assert(writes==6 && s->clock_active==OrchardLatchBase+n);
    if (n%2) {
        orchard_cross_event event={0};
        assert(!orchard_predict_witness(&adapter,p->token,n/2+1,&event,&event));
        assert(s->target.phase==phase && s->clock_active==OrchardLatchBase+n);
    }
    clock_response(us,fault==LatchTag ? Tag : fault==LatchShort ? Short :
        fault==LatchDeclined ? Failed : fault==LatchLate ? Late : fault==LatchZero ? Invalid : Valid);
    switch (fault) {
    case LatchRole: in[9]^=0x20; break;
    case LatchToken: edge->request.reserved_1^=1; break;
    case LatchLink: node.orchard_association^=1; break;
    case LatchOld: node.orchard_cmd[1]^=1; break;
    case LatchSent: out[19]^=1; break;
    case LatchType: edge->request.bss_index=0; break;
    case LatchSize: edge->request.buf_len=sizeof(mlan_ds_misc_cfg); break;
    case LatchStatus: edge->request.buf_len_needed=1; break;
    case LatchFilled: edge->request.data_read_written=1; break;
    case LatchOverflow: __builtin_memset(in+12,0xff,8); break;
    default: break;
    }
    adapter.cmd_sent=MFALSE;
    adapter.data_sent=MTRUE;
    mlan_process_pcie_interrupt_cb(&adapter,RX_CMD_RESP);
    assert(!adapter.mlan_processing && !adapter.cmd_resp_received && adapter.data_sent);
    adapter.data_sent=MFALSE;
    assert(!locked && !timer && !mapped && completions==before+1 && !adapter.curr_cmd &&
           card.cmdrsp_buf==&rx && !s->clock_active && writes==8);
    timed=NULL;
    if (fault==LatchOK) {
        assert(edge->state==OrchardLatchDone && edge->us==us && edge->after_ns==now);
        assert(s->target.phase==(n%2 ? OrchardPredictTrail : OrchardPredictListening));
    } else if (fault==LatchReversed || fault==LatchFar) {
        assert(edge->state==OrchardLatchDone && edge->us==us && edge->after_ns==now);
        assert(s->target.phase==OrchardPredictRetired);
    } else {
        assert(s->target.phase==OrchardPredictRetired && !edge->after_ns);
        assert(fault==LatchLate || (edge->state==OrchardLatchFailed && !edge->us));
    }
}
#endif

/* Compare delivery between worker turns with PCIe interrupt dispatch,
 * including removal on the same turn as the fourth timing response. */
enum anchor_path { SplitCommand, BusyStation, FreeStation, RejectedClock };
static void predict_anchor(orchard_probe *p,unsigned window,unsigned leg,t_u64 us,
                           enum fault response,enum anchor_path path)
{
    orchard_prediction *s=&p->prediction;
    orchard_clock_pair *clocks=&s->anchors[window];
    orchard_clock_io *op=&clocks->io[leg];
    const unsigned phase=leg ? OrchardPredictTrail : OrchardPredictLead;
    const unsigned slot=3+2*window+leg;
    assert(!timed && !pair && !pending && !s->clock_active && clocks->issued==leg);
    assert(s->target.phase==phase && s->count==window && !s->calibration.issued);
    prediction_commands();
    writes=0;
    timed=p;
    now=us*1000;
    predict_main();
    assert(writes==6 && timer && mapped && !locked && adapter.curr_cmd==&node);
    assert(s->clock_active==slot && s->target.phase==phase && clocks->issued==leg+1);
    assert(op->sample.token==p->token+slot && node.pioctl_buf==&op->request);
    predict_main();
    assert(writes==6 && s->clock_active==slot && !peer_gate_clock(p,0));
    const int before=completions;
    clock_response(us,response);
    adapter.cmd_sent=MFALSE;
    if (path==SplitCommand || path==RejectedClock) {
        assert(wlan_pcie_process_cmd_resp(&adapter)==MLAN_STATUS_SUCCESS);
        assert(adapter.cmd_resp_received && writes==8 && !locked && !mapped && !card.cmdrsp_buf);
        adapter.cmd_resp_received=MFALSE;
        assert(wlan_process_cmdresp(&adapter)==(response==Tag ? MLAN_STATUS_FAILURE : MLAN_STATUS_SUCCESS));
        assert(s->target.phase==phase);
    } else if (path==FreeStation && window && leg) {
        const mlan_callbacks saved=adapter.callbacks;
        adapter.callbacks.moal_send_packet_complete=dispatch_done;
        prepare_dispatch_queues();
        mlan_process_pcie_interrupt_cb(&adapter,RX_CMD_RESP);
        assert(!adapter.mlan_processing && !adapter.cmd_resp_received && !adapter.data_sent);
        assert(!s->clock_active && !op->sample.request && completions==before+1);
        assert(writes==6 && mapped && timer && node.pioctl_buf==&s->filter.slots[OrchardActionRemove]);
        timed=NULL;
        filtering=&s->filter;
        adapter.callbacks.moal_ioctl_complete=action_done;
        action_exchange(OrchardActionRemove,0);
        action_exchange(OrchardActionVerify,0);
        assert(s->target.phase==OrchardPredictMeasured && filtering->phase==OrchardActionReleased);
        action_end(saved,8);
        return;
    } else {
        adapter.data_sent=MTRUE;
        mlan_process_pcie_interrupt_cb(&adapter,RX_CMD_RESP);
        assert(!adapter.mlan_processing && !adapter.cmd_resp_received && adapter.data_sent);
        assert(writes==8 && s->target.phase==(leg && window ? OrchardPredictClosing : OrchardPredictLead));
        adapter.data_sent=MFALSE;
    }
    assert(!locked && !timer && completions==before+1 && !adapter.curr_cmd && card.cmdrsp_buf==&rx);
    assert(!s->clock_active && !op->sample.request);
    timed=NULL;
    if (response!=Valid) {
        assert(clocks->discard && !op->sample.tsf_us);
        return;
    }
    assert(op->sample.tsf_us==us);
    if (!leg) {
        predict_main();
        assert(s->target.phase==OrchardPredictLead && !s->clock_active);
#ifdef ORCHARD_PEER_LATCH
        if (s->measure) {
            now+=100000;
            firmware_edge(p,2*window,now/1000+50,LatchOK);
            return;
        }
#endif
        ++now;
        predict_main();
        assert(s->target.phase==OrchardPredictListening && !s->clock_active);
    } else if (!window) {
        predict_main();
        if (path==RejectedClock) {
            assert(s->target.phase==OrchardPredictRetired && !s->clock_active && !s->count);
            return;
        }
        assert(s->target.phase==OrchardPredictLead && clocks->consumed && !s->clock_active);
    }
}

/* Independent earlier TSF pair, not the final pair used to schedule TX.
 * Host test anchors deliberately put the narrow sample across zero. */
static void predict_cross(const orchard_peer_binding *link,unsigned window,t_u64 tsf,
                          t_u64 device,t_u64 period,orchard_rx_latch *left,orchard_rx_latch *right,
                          orchard_clock_pair *witnessed,unsigned scenario)
{
    const t_u64 edge=tsf*1000;
    const t_u64 x=device-500000,y=device+100000;
    const t_u64 ex=period ? x-x%period : 0,ey=period ? y-y%period : 0;
    orchard_cross_event p={*link,window*2+1,7,ex,edge-501000,edge-499000,
                           {x-ex-100,x-ex+100,period}};
    orchard_cross_event q={*link,window*2+2,7,ey,edge+99000,edge+101000,
                           {y-ey-100,y-ey+100,period}};
    orchard_probe *active=adapter.orchard_probe_slot;
    if (scenario<LastInstant) {
        peer_handoff_receipts(now,window+1,&p,&q);
        if (active->prediction.bracketed) {
            assert(active->prediction.target.phase==OrchardPredictTrail);
            return;
        }
    }
    if (active->prediction.bracketed) {
        const t_ptr token=active->token;
        orchard_prediction *s=&active->prediction;
        assert(!orchard_predict_witness(&adapter,token+1,window+1,&p,&q));
        assert(!orchard_predict_witness(&adapter,token,2-window,&p,&q));
        assert(!orchard_predict_cross(&adapter,&s->anchors[window],&p,&q));
        if (window && scenario==AnchorCopied) {
            assert(!orchard_predict_confirm(&adapter,left,right));
            return;
        }
        if (window && scenario>=AnchorWrongLink && scenario<=AnchorLostEra) {
            if (scenario==AnchorWrongLink) ++p.binding.epoch[1];
            if (scenario==AnchorReplayed) p.serial=s->cross_serial;
            if (scenario==AnchorReversed) p.serial=q.serial+1;
            if (scenario==AnchorTooEarly) p.before_ns=s->anchors[window].io[0].sample.after_ns;
            if (scenario==AnchorTooLate) q.after_ns=now+1;
            if (scenario==AnchorClockJump) ++q.generation;
            if (scenario==AnchorLostEra) p.generation=q.generation=s->clock_generation+1;
            assert(!orchard_predict_witness(&adapter,token,window+1,&p,&q));
            return;
        }
        if (window && scenario==AnchorTorn) {
            q.stamp.early_ns+=2000000;
            q.stamp.late_ns+=2000000;
        }
        assert(orchard_predict_witness(&adapter,token,window+1,&p,&q));
        assert(!orchard_predict_witness(&adapter,token,window+1,&p,&q));
        assert(active->prediction.target.phase==OrchardPredictTrail);
        return;
    }
    if (witnessed) {
        orchard_probe *owner=adapter.orchard_probe_slot;
        orchard_prediction *s=&owner->prediction;
        assert(!orchard_predict_cross(&adapter,&owner->prediction.calibration,&p,&q));
        if (window && scenario>=CrossOrder && scenario<=CrossUsed) {
            if (scenario==CrossOrder) witnessed->sequence-=2;
            if (scenario==CrossSerial) p.serial=s->cross_serial;
            if (scenario==CrossOld) witnessed->io[0].sample.before_ns=s->cross_after;
            if (scenario==CrossFuture) witnessed->io[1].sample.after_ns=now+1;
            if (scenario==CrossGeneration) p.generation=q.generation=s->clock_generation+1;
            if (scenario==CrossUsed) witnessed->consumed=1;
            if (scenario==CrossSource) {
                left->clock_generation=right->clock_generation=s->clock_generation;
                assert(!orchard_predict_confirm(&adapter,left,right));
            } else assert(!orchard_predict_cross(&adapter,witnessed,&p,&q));
            assert(s->target.phase==OrchardPredictRetired && s->count==1);
            assert(!orchard_predict_cross(&adapter,witnessed,&p,&q));
            return;
        }
        assert(orchard_predict_cross(&adapter,witnessed,&p,&q) && witnessed->consumed);
        assert(!orchard_predict_cross(&adapter,witnessed,&p,&q));
        return;
    }
    orchard_clock_sample a={.epoch=link->epoch[0],.association=link->association,
        .before_ns=edge-580000,.after_ns=edge-579000,.tsf_us=tsf-580,.channel=link->channel,
        .token=9101+window*2};
    __builtin_memcpy(a.bssid,station.curr_bss_params.bss_descriptor.mac_address,6);
    orchard_clock_sample b=a;
    b.before_ns=edge+130000;
    b.after_ns=edge+131000;
    b.tsf_us=tsf+130;
    ++b.token;
    assert(orchard_cross_pair(&adapter,link,&a,&b,&p,&q,100,left,right));
    assert(left->last_us<tsf && right->first_us>tsf);
}

extern void peer_handoff_home(t_u64,_Bool,_Bool);

#ifdef ORCHARD_HOME_RECEIPTS
/* Pass adapter-addressed data through the same PCIe completion as the
 * management test. No additional station policy or clock query. */
static void home_receipt_ring(orchard_probe *p,int after)
{
    orchard_prediction *s=&p->prediction;
    const t_u32 original=s->home,phase=s->target.phase,filter=s->filter.phase;
    assert(!!(original&OrchardHomeTimed)==after && !adapter.orchard_policy.receipts);
    const unsigned base=Rx_PD_SIZEOF((&adapter)),offset=base+sizeof(rxpd_extra_info);
    assert(phase==(after ? OrchardPredictReceived : OrchardPredictListening));
    ingress.normal=1;
    for (unsigned n=0;n<2;++n) {
        const unsigned received=ingress.received,released=ingress.released;
        mlan_buffer *slot=card.rx_buf_list[ingress.progressed%RingSize];
        t_u8 *hdr=rx_device_bytes(slot);
        __builtin_memset(hdr,0,RxBytes);
        store16(hdr,PCIE_INTF_HEADER_LEN+offset+70);
        store16(hdr+2,MLAN_TYPE_DATA);
        t_u8 *raw=hdr+PCIE_INTF_HEADER_LEN;
        RxPD *pd=(RxPD *)raw;
        pd->rx_pkt_length=70;
        pd->rx_pkt_offset=offset;
        pd->rx_info=(p->result.channel<<5)|BAND_5GHZ;
        pd->flags=RXPD_FLAG_UCAST_PKT|RXPD_FLAG_EXTRA_HEADER|RXPD_FLAG_RADIOTAP_HEADER_EXTRA;
        t_u8 *stamp=raw+base+__builtin_offsetof(rxpd_extra_info,timestamp);
        stamp[0]=200; stamp[8]=1; stamp[10]=2; stamp[11]=3-n;
        t_u8 *frame=raw+offset;
        __builtin_memcpy(frame,p->result.local[0],6);
        frame[6]=2; frame[11]=7; frame[12]=0x86; frame[13]=0xdd;
        frame[14]=0x60; frame[19]=16; frame[20]=59; frame[21]=255;
        if (!n) {
            mlan_buffer probe={0};
            probe.pbuf=hdr;
            probe.data_offset=PCIE_INTF_HEADER_LEN;
            probe.data_len=offset+70;
            probe.total_pcie_buf_len=Storage;
            probe.orchard_association=p->link;
            __builtin_memcpy(probe.orchard_rx,p->generation,sizeof(probe.orchard_rx));
            for (unsigned i=0;i<15;++i) {
                mlan_buffer bad=probe;
                const t_u64 saved=now;
                switch (i) {
                case 0: ++bad.orchard_rx[0]; break;
                case 1: ++bad.orchard_rx[1]; break;
                case 2: ++bad.orchard_association; break;
                case 3: bad.status_code=1; break;
                case 4: bad.data_offset=Storage; break;
                case 5: bad.total_pcie_buf_len=1; break;
                case 6: bad.pbuf=NULL; break;
                case 7: frame[0]^=2; break;
                case 8: pd->bss_type=MLAN_BSS_TYPE_WIFIDIRECT; break;
                case 9: pd->flags^=RXPD_FLAG_UCAST_PKT; break;
                case 10: s->target.phase=OrchardPredictRetired; break;
                case 11: s->filter.phase=OrchardActionReleased; break;
                case 12: now=p->result.requested_ns+100000000; break;
                case 13: now=p->result.sampled_ns-1; break;
                case 14: p->box.cancelled=1; break;
                }
                orchard_map_receive(&adapter,&bad,MLAN_TYPE_DATA);
                if (i==7) frame[0]^=2;
                if (i==9) pd->flags^=RXPD_FLAG_UCAST_PKT;
                pd->bss_type=MLAN_BSS_TYPE_STA;
                now=saved; s->target.phase=phase; s->filter.phase=filter; p->box.cancelled=0;
                assert(s->home==original);
            }
        }
        assert(queue_buffer(slot)==slot);
        const t_u32 kinds=(1u<<ORCHARD_MAP_NARROW)|(n<<ORCHARD_MAP_WIDE);
        assert(s->home==(original|(kinds<<(after ? 16 : 8))));
        t_u8 count=1;
        assert(mlan_rx_process(&adapter,&count)==MLAN_STATUS_SUCCESS && count==1);
        assert(ingress.received==received+1 && ingress.released==released+1 &&
               !adapter.rx_pkts_queued && ingress.spare==slot && !ingress.detached);
        assert(s->target.phase==phase && s->filter.phase==filter &&
               !adapter.orchard_policy.receipts && !s->count && !s->confirmed_ns && !p->publication.state);
    }
    ingress.normal=0;
}
#endif

static void home_first_packet(const orchard_peer_binding *link,const t_u8 fields[77],t_u64 device)
{
#ifdef ORCHARD_PEER_EMBEDDED
    t_u8 direct[77];
    __builtin_memcpy(direct,fields,sizeof(direct));
    __builtin_memcpy(direct+24,link->remote,6);
    binding_clock=1;
    predict_packet(link,direct,device,1,0,0);
    binding_clock=0;
#else
    predict_packet(link,fields,device,1,0,0);
#endif
}

/* No sender supplied by the controller. A claimed interface can wait
 * for one valid sync, not use a reply as a clock or an egress grant. */
static void home_listen(orchard_probe *first,orchard_probe *p,t_u8 fields[77])
{
    binding_clock=0;
    for (unsigned attempt=0;attempt<2;++attempt) {
        adapter.orchard_aw=(orchard_aw_state){0};
#ifdef ORCHARD_PEER_DEMAND
        predict_join(first,p,402+attempt,1,attempt!=0,1);
#else
        predict_identity(first,p,400+attempt,1);
#endif
        orchard_prediction *s=&p->prediction;
        peer_handoff_home(now,1,0);
        assert(s->home==OrchardHomeQueued && s->target.phase==OrchardPredictQueued);
        action_filter(p,1);
        assert(s->home==(OrchardHomeQueued|OrchardHomeOpened));
        const t_u64 tsf=now/1000+1000;
        predict_anchor(p,0,0,tsf-800,Valid,SplitCommand);
        now=tsf*1000+150000;
        if (attempt) {
            orchard_peer_binding candidate=s->peer;
            const t_u8 addr[6]={2,8,0,0,0,2};
            __builtin_memcpy(candidate.remote,addr,6);
            store16(fields+32,65535);
            for (unsigned bad=CorruptAction;bad<=HomeLast;++bad) {
                predict_packet(&candidate,fields,tsf*1000,1,0,bad);
                assert(s->target.phase==OrchardPredictListening && !orchard_neighbor(&adapter,&s->peer) &&
                       !s->pending.stamp.early_ns && !s->management.length && !s->count);
#ifdef ORCHARD_RX_EVIDENCE
                const unsigned high=(bad>=MissingFCS ? OrchardHomeIntegrity : 0) |
                                    (bad>=HomeMissingInfo ? OrchardHomeNoRadio : 0) |
                                    (bad>=HomeBadTime ? OrchardHomeNoStamp : 0);
                assert((s->home&0xffffff)==(high|(bad>=HomeBadTime ? 15u : 7u)));
#ifdef ORCHARD_RX_QUALITY
                const unsigned errors=(bad>=HomeBadTime ? OrchardTimeFormat : 0) |
                    (bad>=HomeNoAccuracy ? OrchardTimeAbsent : 0) |
                    (bad>=HomeOutOfBounds ? OrchardTimeBounds : 0) |
                    (bad>=HomeBadPosition ? OrchardTimePosition : 0);
                assert((s->home&0xff000000)==errors);
#else
                assert(!(s->home&0xff000000));
#endif
#endif
            }
#ifdef ORCHARD_HOME_RECEIPTS
            home_receipt_ring(p,0);
#endif
            home_first_packet(&candidate,fields,tsf*1000);
            assert(s->target.phase==OrchardPredictReceived && s->pending.stamp.early_ns &&
                   orchard_aw_same_peer(&s->peer,&candidate) && (s->home&255)==HomeReceipt);
#ifdef ORCHARD_HOME_RECEIPTS
            home_receipt_ring(p,1);
#ifdef ORCHARD_RX_QUALITY
            assert(s->home==(0x0f303000u|HomeReceipt));
            puts("RX quality: four action time refusals, two station classes and a later valid action.");
#else
            assert(s->home==(0x303000u|HomeReceipt));
#endif
#endif
        }
        now=p->result.requested_ns+100000000;
        peer_handoff_home(now,0,0);
        action_filter(p,-1);
        peer_handoff_home(now,0,1);
        assert(!s->count && !s->confirmed_ns && !p->publication.state && !adapter.orchard_aw.local.revision);
        peer_handoff_stop(now,0,0);
        orchard_aw_disconnected(&adapter.orchard_aw);
        adapter.orchard_probe_slot=NULL;
        adapter.orchard_secondary_owner=NULL;
    }
    puts("Claimed Apple port: quiet and received timeouts removed the filter. No egress or timing grant.");
}

#ifdef ORCHARD_HOME_RECEIPTS
#ifdef ORCHARD_PEER_LATCH
static void home_latch_faults(orchard_probe *first,orchard_probe *p,t_u8 fields[77])
{
    binding_clock=0;
    for (unsigned fault=1;fault<LatchCount;++fault) {
        adapter.orchard_aw=(orchard_aw_state){0};
        predict_join(first,p,430+4*fault+(fault&1),1,fault&1,1);
        orchard_prediction *s=&p->prediction;
        peer_handoff_home(now,1,0);
        action_filter(p,1);
        const t_u64 tsf=now/1000+1000;
        predict_anchor(p,0,0,tsf-800,Valid,SplitCommand);
        orchard_peer_binding candidate=s->peer;
        const t_u8 remote[6]={2,8,0,0,0,2};
        __builtin_memcpy(candidate.remote,remote,6);
        now=tsf*1000+50000;
        home_first_packet(&candidate,fields,tsf*1000);
        assert(s->target.phase==OrchardPredictReceived && s->pending.stamp.early_ns);
        const t_u64 when=fault==LatchReversed ? tsf-10 : fault==LatchFar ? tsf+1001 :
            fault==LatchOffset ? tsf+650 : tsf+100;
        firmware_edge(p,1,when,fault>=LatchOffset ? LatchOK : (enum latch_fault)fault);
        if (fault>=LatchOffset) {
            orchard_cross_event *w=&s->witnesses[fault&1];
            switch (fault) {
            case LatchOffset: break; // Outside station interval despite valid peer ordering.
            case LatchSerial: ++w->serial; break;
            case LatchGeneration: ++w->generation; break;
            case LatchEpoch: ++w->era_ns; break;
            case LatchPrecision: --w->stamp.late_ns; break;
            case LatchBody: ++s->edges[0].body; break;
            case LatchMoved: ++w->before_ns; break;
            case LatchShift: ++s->edges[1].us; break;
            default: assert(0);
            }
            predict_anchor(p,0,1,tsf+160,Valid,RejectedClock);
        }
        assert(!s->count && !s->confirmed_ns && !s->cross_serial && !s->clock_active &&
               !p->publication.state && !adapter.orchard_aw.local.revision);
        action_filter(p,-1);
        peer_handoff_home(now,0,1);
        assert(station.media_connected && station.port_open && orchard_clock_idle(&adapter));
        peer_handoff_stop(now,0,0);
        orchard_aw_disconnected(&adapter.orchard_aw);
        adapter.orchard_probe_slot=NULL;
        adapter.orchard_secondary_owner=NULL;
    }
    printf("Paired BSS clocks: %u refusals, filter released and station intact. No transmission.\n",LatchCount-1);
}
#endif

#ifdef ORCHARD_PEER_FOLLOW
static void follow_refusals(const orchard_probe *p)
{
    const orchard_prediction *s=&p->prediction;
    const orchard_follower *f=&s->follow;
    for (unsigned i=0;i<22;++i) {
        orchard_follower test=*f;
        orchard_follow_plan plan=f->plan;
        t_u64 sample=s->last_ns;
        test.state=OrchardFollowOffered;
        switch (i) {
        case 0: ++plan.source.probe; break;
        case 1: ++plan.source.confirmed_ns; break;
        case 2: plan.source.master[5]^=2; break;
        case 3: plan.period=0; break;
        case 4: plan.mode=0; break;
        case 5: plan.channel=6; break;
        case 6: plan.slots[5]=32; break;
        case 7: for (unsigned j=0;j<16;++j) plan.slots[16+j*12]=36; break;
        case 8: sample=f->source.confirmed_ns+16384000; break;
        case 9: sample=f->source.confirmed_ns-1; break;
        case 10: test.state=OrchardFollowReady; break;
        case 11: test.state=OrchardFollowTaken; break;
        case 12: test.state=OrchardFollowClosed; break;
        case 13: test.state=OrchardFollowEmpty; break;
        case 14: test.state=OrchardFollowCopying; break;
        case 15: test.source.master[0]|=1; break;
        case 16: __builtin_memset(test.source.master,0,6); break;
        case 17: __builtin_memcpy(test.source.master,p->result.bssid,6); break;
        case 18: __builtin_memcpy(test.source.master,p->result.local[0],6); break;
        case 19: __builtin_memcpy(test.source.master,p->result.local[1],6); break;
        case 20: ++test.source.probe; break;
        case 21: test.source.confirmed_ns=p->result.sampled_ns-1; break;
        }
        if (i>=15) plan.source=test.source;
        assert(!orchard_follow_offer(&test,&p->result,&plan,sample));
    }
}

static void home_follower(orchard_probe *p)
{
    orchard_prediction *s=&p->prediction;
    const orchard_aw_grant *g=&s->target.grant;
    unsigned turns=0;
    assert(s->follow.state==OrchardFollowReady && !s->follow.resumes && !s->local.retired);
    follow_refusals(p);
    while (now<g->slot.start_ns) {
        assert(turns<17);
        now=peer_follow_due(2,turns);
        peer_follow_turn();
        ++turns;
        predict_main();
        if (now<g->slot.start_ns)
            assert(s->target.phase==OrchardPredictWaiting && !p->change.phase);
    }
    assert(s->target.phase==OrchardPredictArmed && s->follow.state==OrchardFollowTaken);
    assert(!peer_follow_due(4,turns+1) && s->follow.resumes==1);
    assert(orchard_aw_configured(&adapter.orchard_aw.control,g) && p->change.ticket==6);
    assert(!s->local.proof.target && !adapter.orchard_aw.local.revision && !p->publication.state);
    peer_follow_enable(now,0);
    aligned_at=s->follow.start_ns+16384000;
    measure_local(p,NULL);
    aligned_at=0;
    assert(s->follow.resumes==3 && !p->publication.state);
    const orchard_local_aw *local=&adapter.orchard_aw.local;
    assert(local->counter==(t_u16)(s->follow.ordinal+1) && local->revision && local->policy==6);
#ifdef ORCHARD_PEER_EMBEDDED
    assert(!!s->local.edge.revision==!(local->counter&3));
    if (s->local.edge.revision)
        assert(s->local.edge.ordinal==s->follow.ordinal+1 && s->local.edge.value.sequence==local->counter);
#endif
    now=peer_follow_due(10,turns+2);
    assert(now==local->open_ns);
    peer_follow_turn();
    assert(!peer_follow_due(11,turns+3));
    predict_main();
    assert(p->publication.state==OrchardReplyReady);
    peer_follow_enable(now,1);
    for (unsigned j=0;j<6;++j) {
        orchard_sync_request expected={0};
        assert(orchard_follow_record(&s->follow.plan,fields_sync[j],&expected));
        peer_handoff_read(now,&expected);
    }
    follow_duplex(p,g);
    peer_follow_enable(now,1);
    now=p->publication.until_ns+1;
    predict_main();
    assert(!p->publication.state);
    peer_follow_enable(now,0);
    printf("Direct follower: %u host wakes, six controls and six replies, one expired window.\n",turns+3);
}
#endif

/* Start with no remote, as the desktop worker does. Synthetic receipt
 * pairs are independent of the station completions counted above. */
static void home_visit(orchard_probe *first,orchard_probe *p,const t_u8 normal[77])
{
    unsigned projected=0;
    binding_clock=1;
#ifdef ORCHARD_PEER_EMBEDDED
    const unsigned trials=12;
#else
    const unsigned trials=4;
#endif
    for (unsigned trial=0;trial<trials;++trial) {
        adapter.orchard_aw=(orchard_aw_state){0};
        predict_join(first,p,410+4*trial+(trial&1),1,trial&1,1);
        orchard_prediction *s=&p->prediction;
        peer_handoff_home(now,1,0);
        action_filter(p,1);
        assert(s->bracketed && !orchard_neighbor(&adapter,&s->peer));
        orchard_peer_binding candidate=s->peer;
        const t_u8 remote[6]={2,8,0,0,0,2};
        __builtin_memcpy(candidate.remote,remote,6);
        t_u8 fields[77];
        __builtin_memcpy(fields,normal,sizeof(fields));
        __builtin_memcpy(fields+24,remote,6);
        for (unsigned n=0;n<16;++n) {
            fields[45+2*n]=n && trial<4 ? 6 : 44;
            fields[46+2*n]=n && trial<4 ? 81 : 128;
        }
        const t_u64 anchor=now/1000+1000;
        const unsigned starts[]={0,1,2,0,2,3,65534,65535,0,1,3,65535};
        const unsigned start=starts[trial];
        const unsigned step=trial<8 ? 1 : trial<10 ? trial-6 : 4;
        const unsigned gap=trial==3 ? 20480 : 16384*step;
        for (unsigned j=0;j<2;++j) {
            const t_u64 tsf=anchor+j*gap;
#ifdef ORCHARD_PEER_LATCH
            assert(s->measure);
            const t_u64 device=tsf*1000;
#else
            const t_u64 device=(tsf+8765432)*1000;
#endif
            fields[4]=56-16*((start+j*step)&3);
            store16(fields+32,(t_u16)(start+j*step));
            predict_anchor(p,j,0,tsf-800,Valid,FreeStation);
#ifdef ORCHARD_PEER_LATCH
            now=tsf*1000+50000;
#else
            now=tsf*1000+150000;
#endif
#ifdef ORCHARD_PEER_EMBEDDED
            const t_u64 requested=s->registration.requested_ns;
            const unsigned lead=2*j;
            assert(s->edges[lead].state==OrchardLatchDone);
            // Not a direct root, a 32-bit timestamp, and a descriptor from
            // before the actual first GET. None can advance the listener.
            binding_clock=0;
            predict_packet(&candidate,fields,device,1,0,0);
            binding_clock=1;
            predict_packet(&candidate,fields,device,1,1,0);
            predict_packet(&candidate,fields,s->edges[lead].us*1000,1,0,0);
            if (j) {
                t_u8 repeated[77];
                __builtin_memcpy(repeated,fields,sizeof(repeated));
                repeated[4]=56-16*(start&3);
                store16(repeated+32,(t_u16)start);
                predict_packet(&candidate,repeated,device,1,0,0);
            }
            assert(s->target.phase==OrchardPredictListening && s->count==j &&
                   !s->pending.stamp.early_ns && !s->management.length &&
                   s->edges[lead+1].state==OrchardLatchEmpty && s->filter.window==j+1 &&
                   s->registration.requested_ns==requested &&
                   orchard_neighbor(&adapter,&s->peer)==(j!=0));
#endif
#ifdef ORCHARD_PEER_EMBEDDED
            const unsigned lengths[]={0,0,0,0,71,73,55,55,0,73,55,55};
            embedded_length=lengths[trial];
#endif
            predict_packet(&candidate,fields,device,1,0,0);
#ifdef ORCHARD_PEER_EMBEDDED
            embedded_length=0;
#endif
            assert(s->target.phase==OrchardPredictReceived && s->pending.stamp.early_ns &&
                   orchard_aw_same_peer(&s->peer,&candidate) && s->pending.timing.home==(trial<4 ? 1 : 0xffff) &&
                   orchard_aw_direct_source(&s->pending.timing,&candidate));
#ifdef ORCHARD_PEER_LATCH
            firmware_edge(p,2*j+1,tsf+100,LatchOK);
#else
            predict_cross(&candidate,j,tsf,device,0,NULL,NULL,NULL,InsideClock);
#endif
            predict_anchor(p,j,1,tsf+160,Valid,FreeStation);
        }
        assert(s->count==2 && s->anchors[0].consumed && s->anchors[1].consumed &&
               s->cross_serial==4 && s->filter.phase==OrchardActionReleased);
        peer_handoff_home(now,0,1);
        peer_handoff_management(now,0,fields);
#ifdef ORCHARD_PEER_FOLLOW
        assert(s->follow.locked==(trial<2 || trial>=4));
        if (s->follow.locked) assert(s->follow.ordinal==start+step);
        assert(!!s->local.read_local==(trial<2 || trial>=4));
        assert(s->follow.state==(trial==2 ? OrchardFollowClosed : OrchardFollowReady));
        peer_handoff_oscillator(&now);
#endif
        prediction_commands();
#ifdef ORCHARD_SINGLE_VISIT
        const int valid=trial<2 || trial>=4;
        assert(orchard_aw_short_witnessed(s,MTRUE) && !orchard_aw_short_witnessed(s,MFALSE));
        for (unsigned fault=0;fault<13;++fault) {
            orchard_prediction test=*s;
            switch (fault) {
            case 0: test.bracketed=MFALSE; break;
            case 1: test.count=1; break;
            case 2: test.cross_serial=0; break;
            case 3: test.cross_after=0; break;
            case 4: test.anchors[0].consumed=0; break;
            case 5: test.anchors[1].consumed=0; break;
            case 6: test.filter.phase=OrchardActionOpen; break;
            case 7: test.filter.phase=OrchardActionUncertain; break;
            default: test.home&=~(1u<<(fault-8)); break;
            }
            assert(!orchard_aw_short_witnessed(&test,MTRUE));
        }
#else
        const int valid=0;
#endif
        predict_calibrate(p,InsideClock,1,!valid);
        const orchard_home_slot slot=s->target.grant.slot;
        if (valid) {
            const t_u64 edge=(anchor+gap+8192)*1000;
            assert(s->target.phase==OrchardPredictWaiting && slot.start_ns>edge &&
                   slot.end_ns>slot.start_ns && slot.end_ns<edge+16384000);
            ++projected;
        } else assert(s->target.phase==OrchardPredictRetired && !slot.start_ns && !slot.end_ns);
        assert(!p->change.phase && !p->publication.state && !adapter.orchard_aw.local.revision);
#ifdef ORCHARD_PEER_FOLLOW
        if (valid) home_follower(p);
        peer_handoff_stop(now,0,valid ? 6 : 0);
#else
        peer_handoff_stop(now,0,0);
#endif
        orchard_aw_disconnected(&adapter.orchard_aw);
        adapter.orchard_probe_slot=NULL;
        adapter.orchard_secondary_owner=NULL;
    }
    binding_clock=0;
    printf("Single visit through PCIe and controller: %u/%u bounded projections, no transmission. Synthetic clocks.\n",projected,trials);
}
#endif

static void predict_run(orchard_probe *p,t_u8 fields[77],unsigned i,int replace)
{
    orchard_prediction *s=&p->prediction;
    orchard_peer_binding link={.remote={2,8,0,0,0,2},.channel=44,.association=p->link};
    __builtin_memcpy(link.epoch,p->generation,sizeof(link.epoch));
    __builtin_memcpy(link.local,p->result.local[1],6);
    assert(!orchard_predict_begin(&adapter,&link,0,100000));
    if (i==BadPeer) {
        __builtin_memcpy(link.remote,link.local,6);
        assert(!orchard_predict_begin(&adapter,&link,100,100000));
        return;
    }
    if (i==BadBudget) {
        assert(!orchard_predict_begin(&adapter,&link,100,16384000));
        return;
    }
    const int via_gate=i<LastInstant || i>=EndDuringAction;
    binding_clock=i==InsideNext && !replace && !local_fault;
    const int automated=binding_clock || i==LastInstant || (i>=AnchorLeadLate && i<=AnchorOverlap) ||
                        (!replace && (i==InsideClock || i==WrappedNS || i==WrappedUS));
    const enum anchor_path path=!(via_gate && automated) ? SplitCommand :
                                i==WrappedNS ? BusyStation : FreeStation;
    if (via_gate) {
        peer_handoff_observe(now,&link,automated,binding_clock ? &now : NULL,watch_round!=0);
        assert(s->target.phase==OrchardPredictQueued && !adapter.orchard_aw.prediction);
        predict_main(); // busy station
        assert(s->target.phase==OrchardPredictQueued && !adapter.orchard_aw.prediction);
    } else assert(orchard_predict_begin(&adapter,&link,100,100000));
    assert(!orchard_predict_begin(&adapter,&link,100,100000));
    assert(s->target.phase==(via_gate ? OrchardPredictQueued : OrchardPredictOpening));
    assert(!peer_gate_clock(p,0));
    if (automated && !via_gate) {
        assert(!orchard_predict_bracket(&adapter,p->token+1));
        assert(orchard_predict_bracket(&adapter,p->token));
        assert(!orchard_predict_bracket(&adapter,p->token));
    }
    assert(!!s->bracketed==automated);
    action_filter(p,1);
    assert(!orchard_predict_bracket(&adapter,p->token));
    assert(!peer_gate_clock(p,0));
    const t_u64 anchor=now/1000+1000;
    const int witnessed=i==CrossReuse || (i>=CrossOrder && i<=ClockStopped);
    static orchard_clock_pair anchors[2];
    assert(!pending && !pair);
    __builtin_memset(anchors,0,sizeof(anchors));
    for (unsigned j=0;j<2;++j) {
        const int small=i==WrappedNS || i==WrappedUS || (i>=WrongPeriod && i<=WidthRX);
        const int narrow=small && !(i==WidthRX && j);
        const unsigned nanos=small ? i!=WrappedUS : j;
        const t_u64 tick=((t_u64)1<<32)*(nanos ? 1 : 1000),tsf=anchor+j*65536;
        const t_u64 device=small ? tick*3+j*65536000 : (tsf+8765432)*1000;
        orchard_rx_latch left={link,device-500000,tsf-501,tsf-499,narrow ? tick : 0,small ? 7 : 0};
        orchard_rx_latch right={link,device+100000,tsf+99,tsf+101,narrow ? tick : 0,small ? 7 : 0};
        const int measure=witnessed && (i!=CrossMix || j);
        if (automated) {
            predict_packet(&link,fields,device,nanos,narrow,0);
            assert(s->target.phase==OrchardPredictLead && !s->pending.stamp.early_ns);
            const int late=j && i==AnchorLeadLate;
            predict_anchor(p,j,0,tsf-800,late ? Late : Valid,path);
            if (late) {
                action_filter(p,-1);
                return;
            }
        } else if (measure) {
            prediction_commands();
            dispatch=0;
            pair=&anchors[j];
            now=tsf*1000-800000;
            exchange(&pair->io[0],p->token+3+2*j,tsf-800,Valid);
            pair=NULL;
        }
        now=tsf*1000+150000;
        store16(fields+3+29,j ? 3 : 65535);
        for (unsigned bad=CorruptAction;bad<=BrokenFCS;++bad) {
            predict_packet(&link,fields,device,nanos,narrow,bad);
            assert(s->target.phase==OrchardPredictListening);
        }
        if (j && i==DifferentMaster) ++fields[3+26];
        if (j && i==SameCounter) store16(fields+3+29,65535);
        predict_packet(&link,fields,device,nanos,narrow,0);
        if (j && i==DifferentMaster) --fields[3+26];
        assert(s->target.phase==OrchardPredictReceived && s->pending.stamp.early_ns<device);
        if (fields[46]==128) {
            assert(s->pending.timing.primary_rate==(j ? 12 : 5));
            assert(s->pending.stamp.early_ns==device-(j ? 3000 : 22000));
            assert(s->pending.stamp.late_ns==device+(j ? 22001 : 8000));
            if (j) assert(s->management.length==117 && !__builtin_memcmp(s->management.bytes+40,fields,77));
        }
        if (i<LastInstant) peer_handoff_management(now,-1,fields);
        predict_packet(&link,fields,device+200000,nanos,narrow,0); // must not replace the captured sample
        assert(s->target.phase==OrchardPredictReceived && s->pending.stamp.early_ns<device);
        if (j && i>=DisconnectRX && i<=CountryRX) {
            if (i==DisconnectRX) orchard_aw_disconnected(&adapter.orchard_aw);
            if (i==WrongStamp) ++right.binding.epoch[0];
            if (i==WrongPeriod) right.period_ns=0;
            if (i==ResetRX) left.clock_generation=right.clock_generation=8;
            if (i==OldTime) left.device_ns=s->device_ns;
            if (i==CountryRX) ++adapter.country_code[2];
            assert(!orchard_predict_confirm(&adapter,&left,i==NoSecond ? NULL : &right));
            if (i==CountryRX) --adapter.country_code[2];
            assert(!orchard_predict_confirm(&adapter,&left,&right));
            action_filter(p,-1);
            return;
        }
        if (automated) {
            if (via_gate) peer_handoff_confirm(now,j+1,&left,&right);
            predict_cross(&link,j,tsf,device,narrow ? tick : 0,&left,&right,NULL,i);
            if (j && i>=AnchorCopied && i<=AnchorLostEra) {
                assert(s->target.phase==OrchardPredictRetired && s->anchors[1].issued==1);
                action_filter(p,-1);
                return;
            }
            predict_packet(&link,fields,device+300000,nanos,narrow,0);
            assert(s->target.phase==OrchardPredictTrail && s->pending.stamp.early_ns<device);
            predict_anchor(p,j,1,tsf+160,j && i==AnchorTrailTag ? Tag : Valid,path);
            if (j && i>=AnchorTrailTag && i<=AnchorOverlap) {
                if (i==AnchorOverlap) s->anchors[1].io[0].sample.before_ns=s->cross_after;
                action_filter(p,-1);
                assert(!s->calibration.issued && !s->clock_active && s->count==1);
                return;
            }
            if (j) break;
        } else if (via_gate) {
            predict_cross(&link,j,tsf,device,narrow ? tick : 0,&left,&right,NULL,i);
            peer_handoff_confirm(now,j+1,&left,&right);
            assert(s->target.phase==OrchardPredictLatched);
            predict_main();
            assert(s->target.phase==OrchardPredictLatched && s->count==j);
            if (j) break; // second confirmation and filter release run on the same turn
            const mlan_callbacks saved=adapter.callbacks;
            action_start(p);
            assert(s->target.phase==OrchardPredictListening && filtering->window==2);
            action_end(saved,0);
        } else if (measure) {
            prediction_commands();
            dispatch=0;
            pair=&anchors[j];
            now=tsf*1000+160000;
            exchange(&pair->io[1],p->token+3+2*j,tsf+160,Valid);
            predict_cross(&link,j,tsf,device,narrow ? tick : 0,&left,&right,pair,i);
            pair=NULL;
            if (j && i>=CrossOrder && i<=CrossUsed) {
                action_filter(p,-1);
                return;
            }
        } else assert(orchard_predict_confirm(&adapter,&left,&right));
        assert(!orchard_predict_confirm(&adapter,&left,&right));
        assert(s->count==j+1 && !s->pending.stamp.early_ns);
    }
    if (path!=FreeStation) {
        const unsigned queued=path==BusyStation ? OrchardPredictClosing :
            automated ? OrchardPredictTrail : via_gate ? OrchardPredictLatched : OrchardPredictClosing;
        assert(s->target.phase==queued && !peer_gate_clock(p,0));
        action_filter(p,0);
    }
    if (automated) assert(s->anchors[0].consumed && s->anchors[1].consumed && s->cross_serial==4);
    assert(s->target.phase==OrchardPredictMeasured && s->count==2 && !s->pending.stamp.early_ns);
    if (i>=EndDuringAction) {
        peer_handoff_management(now,12+(i==EndAfterAction),fields);
        assert(!peer_gate_clock(p,0));
        peer_handoff_stop(now,0,0);
        predict_main();
        return;
    }
    // One real gate-to-clock handoff; other cases independently exercise
    // the lower-level clock worker even when the test pool rejects a frame.
    const int started=i==InsideClock && !replace;
    if (started) {
        s->wake=predict_wake;
        s->wake_context=&adapter;
    }
    if (i<LastInstant) {
        const unsigned n=i+replace*LastInstant;
        peer_handoff_management(now,n==InsideClock ? 0 : n ? n : InsideClock,fields);
    }
    prediction_commands();
    const orchard_clock_pair *calibrated=&s->calibration;
    if (i==InsideClock || i==InsideNext || i==LastInstant || (i>=ClockGate && i<=ClockStopped)) {
        predict_calibrate(p,i,started,0);
        if (i>LastInstant) return;
    } else {
        static orchard_clock_pair requests;
        __builtin_memset(&requests,0,sizeof(requests));
        dispatch=1;
        pair=&requests;
        // Repeated scenarios have distinct registrations. The two clock
        // replies follow the renewed probe's three address requests.
        const t_ptr clock_token=p->token+(s->cross_serial ? 7 : 3)
                                -(i==PriorProbe ? 14 : i==CrossReuse ? 2 : 0);
        for (unsigned j=0;j<2;++j) {
            now+=400000;
            exchange(&pair->io[j],clock_token,now/1000,Valid);
        }
        if (i>=DifferentMaster && i<=AlreadyUsed) {
            if (i==WrongOwner) pair->adapter=NULL;
            if (i==TokenSwap) ++pair->io[1].sample.token;
            if (i==PriorClock) pair->io[0].sample.before_ns=s->last_ns-1;
            if (i==AlreadyUsed) pair->consumed=1;
            assert(!orchard_predict_project(&adapter,pair));
            assert(!orchard_predict_project(&adapter,pair));
            pair=NULL;
            return;
        }
        assert(orchard_predict_project(&adapter,pair));
        assert(pair->consumed && !orchard_predict_project(&adapter,pair));
        calibrated=pair;
        pair=NULL;
    }
    assert(s->target.phase==OrchardPredictWaiting && !p->change.phase);
    const orchard_home_slot slot=s->target.grant.slot;
    if (started) assert(wake_checks==1);
    aligned_at=0;
    if (boundary_fault || (i==InsideNext && (!local_fault || align_fault))) {
        // The model station and the separate host scheduler are phase
        // locked. The boundary precedes the predicted opening guard.
        aligned_at=(anchor+65536+8192)*1000;
        assert(now<aligned_at-200000 && aligned_at+200000<slot.start_ns);
        active_tick=(orchard_local_tick){.binding=link,.generation=79,.ordinal=65539};
        if (boundary_fault==10) ++active_tick.ordinal;
        __builtin_memcpy(active_tick.master,s->target.grant.master,6);
        if (!binding_clock) {
            s->local.read_local=read_ordinal;
            s->local.context=&active_tick;
        }
        if (!boundary_fault) {
            t_u64 turns[17];
            const unsigned count=peer_early_trace(p,now,turns);
            assert(count>2 && count<=17 && turns[count-1]==slot.start_ns);
            for (unsigned n=0;n+1<count;++n) {
                assert(now<turns[n] && turns[n]<slot.start_ns);
                now=turns[n];
                predict_main();
                assert(s->target.phase==OrchardPredictWaiting && !p->change.phase &&
                       !s->local.clocks.issued && !p->publication.state);
            }
            const orchard_boundary *edge=&s->local.proof.boundary;
            assert(edge->lower_ns<aligned_at && edge->upper_ns>=aligned_at &&
                   edge->upper_ns-edge->lower_ns==500000);
        } else {
            now=aligned_at-200000;
            predict_main();
            assert(s->local.proof.boundary.lower_ns==now && !s->local.proof.boundary.upper_ns);
            now=aligned_at+200000;
            switch (boundary_fault) {
            case 1: s->local.read_local=NULL; break;
            case 2: ++active_tick.generation; break;
            case 3: ++active_tick.ordinal; break;
            case 4: ++active_tick.master[5]; break;
            case 5: ++active_tick.binding.association; break;
            case 7: now=aligned_at+800001; break;
            case 8: now=aligned_at-200001; break;
            case 9: now=slot.start_ns; break;
            }
            predict_main();
            if (boundary_fault==10) {
                assert(s->target.phase==OrchardPredictWaiting);
                now=slot.start_ns;
                predict_main();
            }
            assert(s->target.phase==OrchardPredictRetired && !p->change.phase &&
                   !s->local.clocks.issued && !s->clock_active && !p->publication.state &&
                   !adapter.orchard_aw.local.revision);
            return;
        }
        assert(!p->change.phase && !p->publication.state && !adapter.orchard_aw.local.revision);
    }
    if (!aligned_at) {
        now=slot.start_ns-1;
        predict_main();
    }
    if (started) assert(wake_checks==1);
    assert(s->target.phase==OrchardPredictWaiting && !p->change.phase);
    now=slot.start_ns;
    const t_u64 end=slot.end_ns-slot.worst_ns;
    if (i==LastInstant) now=end;
    if (i>=TooLate) {
        if (i==TooLate) now=end+1;
        if (i==Reverse) now-=2;
        if (i==Disconnect) orchard_aw_disconnected(&adapter.orchard_aw);
        if (i==RejoinNow) orchard_association_changed(&station);
        if (i==PolicyMoved) ++adapter.orchard_aw.policy;
        if (i==CountryMoved) ++adapter.country_code[0];
        if (i==ChannelMoved) ++station.curr_bss_params.bss_descriptor.channel;
        if (i==CancelledProbe) orchard_host_probe_abort(p);
        if (i==AddressMoved) ++adapter.priv[1]->curr_addr[5];
        if (i>=InterruptedStart) {
            clock_read=0;
            clock_scenario=i;
            adapter.callbacks.moal_get_boot_ktime=predict_clock;
        }
        predict_main();
        adapter.callbacks.moal_get_boot_ktime=continuous;
        if (i==CountryMoved) --adapter.country_code[0];
        if (i==ChannelMoved) --station.curr_bss_params.bss_descriptor.channel;
        if (i==AddressMoved) --adapter.priv[1]->curr_addr[5];
        return;
    }
    predict_main();
    assert(s->target.phase==OrchardPredictArmed && p->change.phase==OrchardChangeIdle);
    assert(p->change.last_ns==now && p->change.target.slot.start_ns==slot.start_ns);
    assert(p->change.target.slot.end_ns==slot.end_ns && !p->change.ticket);
    assert(orchard_aw_same_peer(&p->change.target.peer,&link));
    if (i==LastInstant) {
        assert(p->change.until_ns==now);
        return;
    }
    ++now;
    predict_main();
    assert(p->change.last_ns+1==now && !p->publication.state && !adapter.orchard_aw.local.revision);
    predict_controls(p,calibrated,i,replace);
}

static void prediction_cases(t_u8 fields[77])
{
    boundary_cases();
    announcement_bounds();
    for (int snr=-128;snr<128;++snr) for (int nf=-128;nf<128;++nf) {
        const int ok=nf>0 && nf>snr && nf-snr<=127;
        assert(orchard_management_signal(snr,nf)==(ok ? snr-nf : 0));
    }
    static orchard_probe first,second;
    chan_freq_power_t region={.channel=44,.freq=5220};
    adapter.region_channel[0]=(region_chan_t){.valid=1,.band=BAND_A,.num_cfp=1,.pcfp=&region};
    __builtin_memset(&ingress,0,sizeof(ingress));
    ingress_setup();
    action_failures(&first,&second);
    action_cancel(&first,&second);
    observation_failures(&first,&second);
    /* Repeat the six complete exchanges with a port replacement in
     * the final GET, separately from normal expiration. */
    for (unsigned turn=0;turn<PredictEnd+LastInstant;++turn) {
        const int replace=turn>=PredictEnd;
        const unsigned i=replace ? turn-PredictEnd : turn;
        adapter.orchard_aw=(orchard_aw_state){0};
        int changed=0;
#ifdef ORCHARD_PEER_STANDBY
        changed=!replace && (i==WrappedNS || i==WrappedUS);
#endif
        predict_join(&first,&second,turn,i<LastInstant || i>=EndDuringAction,changed,0);
        if (i==InsideClock && !replace) {
            // Exercise both rate endpoints through clock projection and
            // the successful management handoff, without changing the plan.
            t_u8 primary[77];
            __builtin_memcpy(primary,fields,sizeof(primary));
            for (unsigned k=0;k<16;++k) primary[46+2*k]=128;
            predict_run(&second,primary,i,replace);
        } else if (i==InsideNext && !replace) {
            t_u8 direct[77];
            const t_u8 root[6]={2,8,0,0,0,2};
            __builtin_memcpy(direct,fields,sizeof(direct));
            __builtin_memcpy(direct+24,root,6);
            predict_run(&second,direct,i,replace);
        } else predict_run(&second,fields,i,replace);
        if (i>LastInstant) {
            if (second.prediction.target.phase!=(i==BadBudget ? OrchardPredictOff : OrchardPredictRetired))
                fprintf(stderr,"unexpected prediction %u in phase %u\n",i,second.prediction.target.phase);
            assert(second.prediction.target.phase==(i==BadBudget ? OrchardPredictOff : OrchardPredictRetired));
            assert(second.change.phase==(i>=EndDuringAction ? OrchardChangeCancelled : OrchardChangeUnbound));
            assert(!second.publication.state && !adapter.orchard_aw.local.revision);
        }
        assert(!locked && !mapped && !timer && orchard_clock_idle(&adapter));
        orchard_aw_disconnected(&adapter.orchard_aw);
        if (i!=BadBudget) assert(second.prediction.target.phase==OrchardPredictRetired);
        adapter.orchard_probe_slot=NULL;
        adapter.orchard_secondary_owner=NULL;
        if (changed) __builtin_memcpy(station.curr_addr,startup.original[0],6);
    }
    const unsigned projected_frames=ingress.progressed;
    for (unsigned i=1;i<=28;++i) {
        adapter.orchard_aw=(orchard_aw_state){0};
        local_fault=1+(i-1)%14;
        align_fault=i>14;
        predict_identity(&first,&second,PredictEnd+LastInstant+i,1);
        predict_run(&second,fields,InsideNext,0);
        assert(local_refused==i && !locked && !mapped && !timer && orchard_clock_idle(&adapter));
        assert(!adapter.orchard_aw.local.revision && !second.publication.state);
        orchard_aw_disconnected(&adapter.orchard_aw);
        adapter.orchard_probe_slot=NULL;
        adapter.orchard_secondary_owner=NULL;
    }
    local_fault=0;
    const unsigned measured_frames=ingress.progressed;
    for (unsigned i=1;i<=10;++i) {
        adapter.orchard_aw=(orchard_aw_state){0};
        boundary_fault=i;
        predict_identity(&first,&second,PredictEnd+LastInstant+28+i,0);
        predict_run(&second,fields,LastInstant,0);
        assert(!locked && !mapped && !timer && orchard_clock_idle(&adapter));
        orchard_aw_disconnected(&adapter.orchard_aw);
        adapter.orchard_probe_slot=NULL;
        adapter.orchard_secondary_owner=NULL;
    }
    boundary_fault=0;
    const unsigned original_frames=ingress.progressed;
    for (watch_round=1;watch_round<=WatchRounds+EndRounds;++watch_round) {
        t_u8 direct[77],root[6]={2,8,0,0,0,2};
        __builtin_memcpy(direct,fields,sizeof(direct));
        __builtin_memcpy(direct+24,root,6);
        adapter.orchard_aw=(orchard_aw_state){0};
        predict_identity(&first,&second,PredictEnd+LastInstant+38+watch_round,1);
        predict_run(&second,direct,InsideNext,0);
        assert(!locked && !mapped && !timer && orchard_clock_idle(&adapter));
        orchard_aw_disconnected(&adapter.orchard_aw);
        adapter.orchard_probe_slot=NULL;
        adapter.orchard_secondary_owner=NULL;
    }
    watch_round=0;
    const unsigned before_home=ingress.progressed;
    home_listen(&first,&second,fields);
#ifdef ORCHARD_HOME_RECEIPTS
    assert(ingress.progressed==before_home+HomeLast+1+4 && ingress.received==4);
    puts("Home receipt classes: four station completions, 30 refusals. No timing grant.");
#ifdef ORCHARD_PEER_LATCH
    home_latch_faults(&first,&second,fields);
#endif
    home_visit(&first,&second,fields);
#else
    assert(ingress.progressed==before_home+HomeLast+1);
#endif
    adapter.region_channel[0]=(region_chan_t){0};
    for (unsigned i=0;i<RingSize;++i) {
        const mlan_buffer *p=card.rx_buf_list[i];
        assert(station_test_unmap(p->pbuf+p->data_offset,p->buf_pa,RxBytes,PCI_DMA_FROMDEVICE));
        card.rx_buf_list[i]=NULL;
    }
#ifdef ORCHARD_PEER_EMBEDDED
    enum { FollowTurns=10*EchoTurns };
#elif defined(ORCHARD_PEER_FOLLOW)
    enum { FollowTurns=2*EchoTurns };
#else
    enum { FollowTurns=0 };
#endif
#ifdef ORCHARD_TX_RECEIPT_TURNS
    enum { ReceiptDelayTurns=4*RingSize };
#else
    enum { ReceiptDelayTurns=0 };
#endif
    assert(peer_tx.posted==DispatchTurns+EchoTurns+BurstTurns+OrderTurns+FollowTurns+ReceiptDelayTurns &&
           peer_tx.maps==peer_tx.unmaps);
#ifdef ORCHARD_TX_DRAIN
    assert(drain_reads==peer_tx.posted);
#endif
    station_test_drained(peer_tx.maps,ingress.progressed,RingSize);
    // Each window receives every fault, a valid frame and a duplicate.
    // A late lead skips a window and its trail; bad witnesses skip just the trail.
    const unsigned packets=BrokenFCS-CorruptAction+1+2;
    const unsigned windows=2*(PredictEnd+LastInstant-2)-1;
    const unsigned bracket_frames=4*(6+AnchorOverlap-AnchorLeadLate)-1-(AnchorLostEra-AnchorCopied+1);
    assert(projected_frames==windows*packets+22+EchoTurns+bracket_frames);
    assert(measured_frames==projected_frames+56*packets);
    // These trials take the automatic path, including a frame while
    // each lead and trail clock request is in progress.
    assert(original_frames==measured_frames+20*(packets+2));
    assert(before_home==original_frames+2*(WatchRounds+EndRounds)*(packets+2));
    assert(ingress.released==ingress.progressed);
    printf("Peer prediction: %u frames, %d refusals, last ns, no hardware TX.\n",
           projected_frames,PredictEnd-LastInstant-1);
    puts("Controller fixture: 14 registrations, 72 updates, 72 replies, six replaced ports and 72 stale reads refused.");
    puts("Management: 65536 signal pairs, 24 early refusals, 11 drops, two retirements and one calibration.");
    puts("Action filter: 96 response faults, 8 interruptions, confirmed install and removal or quarantine.");
    puts("Clock worker: same and separate dispatch, 10 refusals, late returns and queue reuse.");
    puts("Station anchors: two independent GET_TSF pairs, nine refusals and distinct projection pair.");
    puts("Worker anchors: six pinned requests, 12 interrupted windows and filter removal.");
    assert(local_accepted==4 && local_aligned==2);
    puts("Aligned phase: two pre-guard edges, two ordinary windows, 14 faults in each path.");
    assert(announcement_ok==2);
    puts("Discovery worker: two local timing records, 58 refusals, 96 mixed schedules rejected. No packet submission.");
    printf("Pre-guard observations: 10 rejected transitions and %u additional frames. No grants.\n",
           original_frames-measured_frames);
    printf("Window continuity: separate 3-GET mailbox, %u refusals. No port or grant renewal.\n",WatchRounds-1);
    printf("Window end: measured 4x16 TU, %u refusals, two new clock addresses. No event posted.\n",
           EndRounds-EndAccepted);
    printf("Worker phase: four local windows, eight fixed request addresses, %u faults, %u additional frames.\n",
           local_refused,measured_frames-projected_frames);
    puts("Station receipt gate: eight timestamp pairs and 160 invalid proofs, including both narrow wraps.");
}
