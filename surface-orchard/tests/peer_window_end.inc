// SPDX-License-Identifier: GPL-2.0-only
// After matching addresses, supply a separate local-clock measurement.
// The old station registration must still expire on its original date.
extern void peer_handoff_end(t_u64,t_u64);
extern unsigned peer_end_turns(t_u64 *,t_u64);
enum { EndBefore=9, EndReply=8, EndTooEarly=1+EndBefore+2*EndReply,
       EndMismatch, EndWrap, EndLeft, EndRight, EndDelayed, EndRounds, EndAccepted=5 };

static void watch_end(orchard_probe *p,unsigned fault)
{
    orchard_window_watch *w=&p->watch;
    orchard_clock_pair *pair=&w->clocks;
    const t_u64 close=aligned_at+65536000;
    t_u64 shift=0;
    assert(w->lease.phase==OrchardEndOffered && w->state==OrchardWatchMatched);
    peer_handoff_end(now,aligned_at);
    assert(w->lease.phase==OrchardEndReady && w->lease.clock.ordinal==w->edge.ordinal);
    assert(w->lease.clock.probe==w->result.probe && w->lease.posted_ns==now);
    now=p->result.requested_ns+100000000;
    assert(now<close-16384000);
    predict_main();
    assert(w->state==OrchardWatchMatched && !w->boundary.generation && !pair->issued);
    t_u64 turns[9];
    const t_u64 drift=fault==EndDelayed ? 100000 : 0;
    const unsigned count=peer_end_turns(turns,drift);
    assert(count==9 && turns[count-2]==close+drift && turns[count-1]==close+drift+500000);
    const int early_fault=fault && fault<=EndBefore;
    if (!early_fault) {
        for (unsigned n=0;n<count-2;++n) {
            assert(now<turns[n]);
            now=turns[n];
            predict_main();
            assert(!pair->issued && w->state==OrchardWatchMatched);
        }
    }

    now=early_fault ? close-200000 : turns[count-3]+1000;
    if (fault==1) now=close;
    if (fault==2) ++w->lease.clock.generation;
    if (fault==3) ++w->lease.clock.ordinal;
    if (fault==4) ++w->lease.clock.probe;
    if (fault==5) orchard_end_cancel(&w->lease);
    if (fault==6) w->lease.clock.expires_ns=now;
    predict_main();
    if (fault>=1 && fault<=6) goto stopped;
    assert(w->state==OrchardWatchMatched && w->boundary.lower_ns==now && !w->boundary.upper_ns);
    assert(!w->end.early && !pair->issued);
    now=early_fault ? close+200000 : turns[count-2];
    if (fault==7) now=close+800001;
    if (fault==8) ++adapter.orchard_aw.policy;
    if (fault==9) w->lease.clock.master[5]^=1;
    predict_main();
    if (fault>=7 && fault<=9) goto stopped;
    assert(w->state==OrchardWatchMatched && w->boundary.upper_ns==now && !pair->issued);
    if (fault==EndTooEarly) {
        const t_u64 upper=now;
        for (unsigned n=0;n<2;++n) {
            now=upper+(n ? 135999 : 1000);
            writes=0;
            predict_main();
            assert(w->state==OrchardWatchMatched && !pair->issued && !writes &&
                   !mapped && !timer && !p->prediction.clock_active && w->boundary.upper_ns==upper);
        }
    }
    if (fault==EndMismatch) w->edge.value.start_us[3]^=1;
    if (fault>=EndWrap && fault<=EndRight) {
        // Translate every station sample by the same amount. No host
        // interval, measurement error or duration changes across cases.
        const t_u64 start=w->edge.early+(w->edge.late-w->edge.early)/2;
        const t_u64 wrap=((start>>32)+2)<<32;
        shift=(fault==EndLeft ? wrap-67584 : fault==EndRight ? wrap+2048 : wrap-32768)-start;
        p->prediction.local.clocks.io[1].sample.tsf_us+=shift;
        w->edge.early+=shift;
        w->edge.late+=shift;
        for (unsigned i=0;i<4;++i)
            w->edge.value.start_us[i]=(t_u8)((start+shift)>>(24-8*i));
        assert((close/1000+shift>=wrap)==(fault!=EndLeft));
        assert((w->edge.late>=wrap)==(fault==EndRight));
    }
    for (unsigned j=0;j<2;++j) {
        const unsigned start=EndBefore+EndReply*j;
        const unsigned n=fault>start && fault<=start+EndReply ? fault-start : 0;
        writes=0;
        now=j ? now+1000 : turns[count-1];
        predict_main();
        assert(p->prediction.clock_active==9+j && pair->issued==1+j && writes==6 && mapped && timer);
        orchard_clock_io *io=&pair->io[j];
        assert(io->sample.token==p->token+14+j && io->sample.request==&io->request);
        predict_main();
        assert(writes==6 && p->prediction.clock_active==9+j && !w->end.early);
        clock_response(io->sample.before_ns/1000+shift+(n==8 ? 10000 : 0),
                       n==1 ? Late : n==2 ? Failed : n==3 ? Tag : n==4 ? Invalid : Valid);
        if (n==5) ++adapter.orchard_aw.policy;
        if (n==6) now=w->lease.clock.expires_ns;
        if (n==7) orchard_end_cancel(&w->lease);
        adapter.cmd_sent=MFALSE;
        adapter.data_sent=MTRUE;
        mlan_process_pcie_interrupt_cb(&adapter,RX_CMD_RESP);
        assert(adapter.data_sent && !adapter.mlan_processing && !locked);
        adapter.data_sent=MFALSE;
        assert(!p->prediction.clock_active && !timer && !mapped && writes==8);
        if (n && (n!=8 || j)) goto stopped;
        if (!j) assert(w->state==OrchardWatchMatched && !w->end.early);
    }
    if (fault && fault!=EndTooEarly && fault<EndLeft) goto stopped;
    assert(w->state==OrchardWatchMatched && pair->consumed && !pair->discard);
    assert(w->end.early<=close/1000+shift && w->end.late>=close/1000+shift &&
           w->end.late-w->end.early<=1000);
    assert(w->end.early>w->edge.late && w->end.confirmed==pair->io[0].sample.tsf_us);
    now=w->lease.clock.expires_ns-1;
    predict_main();
    assert(w->end.early && pair->issued==2 && writes==8);
    ++now;
    predict_main();
stopped:
    assert(w->state==OrchardWatchStopped && !w->edge.revision && !w->end.early &&
           w->lease.phase==OrchardEndStopped && !w->result.probe && w->clocks.discard);
    const unsigned issued=pair->issued;
    predict_main();
    assert(!p->publication.state && !adapter.orchard_aw.local.revision && !mapped && !timer &&
           issued==pair->issued && !p->prediction.clock_active && orchard_clock_idle(&adapter));
}
