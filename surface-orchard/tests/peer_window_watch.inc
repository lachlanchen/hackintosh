// SPDX-License-Identifier: GPL-2.0-only
// Included in the station-ring test, after the matched address fixture.
enum { WatchFaults=8, WatchReads=3*WatchFaults, WatchRounds=1+WatchReads+10 };

static void watch_addresses(orchard_probe *p)
{
    const enum identity_fault faults[WatchFaults]={
        Changed,OtherPort,BadToken,WrongAction,Expired,FailedCommand,Matching,Matching
    };
    orchard_window_watch *w=&p->watch;
    const orchard_peer_registration before=p->result;
    const orchard_prediction *s=&p->prediction;
    assert(timed==p && !readback && !s->clock_active && s->local.proof.marks==4);
    assert(w->state==OrchardWatchReading && w->edge.revision && w->edge.ordinal==65540);
    assert(w->requested_ns>=aligned_at && w->requested_ns<before.requested_ns+100000000);
    assert(w->reads.token==p->token+11 && w->reads.token>s->local.clocks.sequence+1);
    readback=&w->reads;
    for (unsigned j=0;j<3;++j) {
        assert(w->box.active==j+1 && readback->issued==j+1 && readback->completed==j);
        assert(mapped && timer && writes==6 && !p->publication.state && !adapter.orchard_aw.local.revision);
        predict_main();
        assert(writes==6 && w->box.active==j+1);
        const int fail=watch_round>=2 && (watch_round-2)/WatchFaults==j;
        const unsigned fault=fail ? (watch_round-2)%WatchFaults : 0;
        identity_response(j&1,fail ? faults[fault] : Matching);
        if (fault==6) ++adapter.orchard_aw.policy;
        if (fault==7) now=before.requested_ns+100000000;
        adapter.data_sent=MTRUE;
        mlan_process_pcie_interrupt_cb(&adapter,RX_CMD_RESP);
        assert(adapter.data_sent && !adapter.mlan_processing && !locked);
        adapter.data_sent=MFALSE;
        assert(!p->publication.state && !adapter.orchard_aw.local.revision &&
               !adapter.orchard_aw.remote.slot.start_ns && !p->box.active);
        if (fail) {
            assert(w->state==OrchardWatchStopped && !w->edge.revision && !w->result.probe);
            assert(w->box.cancelled && s->local.retired);
            break;
        }
    }
    readback=NULL;
    assert(!w->box.active && !mapped && !timer && writes==8 && orchard_clock_idle(&adapter));
    assert(!__builtin_memcmp(&p->result,&before,sizeof(before)));
    if (watch_round==1 || watch_round>1+WatchReads) {
        assert(w->state==OrchardWatchMatched && w->edge.revision && !w->box.cancelled);
        assert(w->result.requested_ns==w->requested_ns && w->result.sampled_ns==now &&
               w->result.probe==p->token+11 && orchard_registration_link(&p->result,&w->result));
        assert(!orchard_registration_same(&p->result,&w->result) &&
               !orchard_registration_renewed(&p->result,&w->result,w->requested_ns));
        orchard_peer_registration stale={0};
        assert(!orchard_host_probe_read(p,&adapter,p->token,before.requested_ns+100000000,&stale));
        if (watch_round>WatchRounds) {
            watch_end(p,watch_round-WatchRounds-1);
            return;
        }
        now=before.requested_ns+100000000;
        predict_main();
        assert(w->state==OrchardWatchMatched && !p->publication.state && !adapter.orchard_aw.local.revision);
        if (watch_round==1) {
            now=w->requested_ns+99999999;
            predict_main();
            assert(w->state==OrchardWatchMatched && w->last_ns==now);
            ++now;
        } else switch (watch_round-1-WatchReads) {
        case 1: ++w->result.epoch[0]; break;
        case 2: ++w->result.epoch[1]; break;
        case 3: ++w->result.association; break;
        case 4: ++w->result.bssid[5]; break;
        case 5: ++w->result.probe; break;
        case 6: ++w->result.requested_ns; break;
        case 7: ++w->edge.value.master[5]; break;
        case 8: ++adapter.orchard_aw.policy; break;
        case 9: --now; break;
        case 10: ++station.curr_bss_params.bss_descriptor.channel; break;
        }
        predict_main();
        if (watch_round==WatchRounds) --station.curr_bss_params.bss_descriptor.channel;
        assert(w->state==OrchardWatchStopped && !w->edge.revision && !w->result.probe && w->box.cancelled);
    }
    predict_main();
    assert(!adapter.orchard_aw.local.revision && !p->publication.state && writes==8);
}
