// SPDX-License-Identifier: GPL-2.0-only
// Feed the actual scheduled turns back to the C MLAN worker. The timer
// cannot call the reader directly, select an ordinal or create a grant.
extern "C" unsigned peer_early_trace(void *data,t_u64 measured,t_u64 *turns) {
    auto &second=*static_cast<orchard_probe *>(data);
    auto &first=*const_cast<orchard_probe *>(second.original);
    const auto &s=second.prediction;
    const auto &slot=s.target.grant.slot;
    assert(!active && !locked && s.target.phase==OrchardPredictWaiting);
    assert(s.local.read_local && s.calibration.consumed && !s.local.retired);
    const auto previous=clockNs;
    Context h{first,second,first.reads.owner,t_u32(first.token)};
    h.mainCall=active=&h;
    h.windowCall=&h.windowState;
    clockNs=measured;
    scheduled=windowJobs=fault=0;
    peerWindowSchedule(&h,second.token,measured,slot.start_ns,slot.end_ns-slot.worst_ns);
    unsigned count=0;
    while (h.windowState==2) {
        assert(count<17 && count+1==windowJobs && h.windowNext>clockNs);
        assert(dueTicks==uptime+h.windowNext-clockNs);
        turns[count++]=clockNs=h.windowNext;
        peerWindowFired(&h,nullptr);
        assert(scheduled==count && !s.local.proof.boundary.generation && !s.local.clocks.issued);
    }
    assert(count>2 && count==windowJobs && h.windowState==4 && clockNs==slot.start_ns);
    peerWindowFired(&h,nullptr);
    assert(scheduled==count && s.target.phase==OrchardPredictWaiting);
    active=nullptr;
    clockNs=previous;
    scheduled=windowJobs=fault=0;
    return count;
}

static void earlyWakeFaults(t_ptr token) {
    static orchard_probe a{},b{};
    const t_u64 open=18000000,start=open-9000000,latest=open+1000000;
    auto &s=b.prediction;
    for (unsigned i=0;i<17;++i) for (unsigned f=0;f<12;++f) {
        a.box.cancelled=b.box.cancelled=0;
        s.target.phase=OrchardPredictWaiting;
        s.calibration.consumed=1;
        s.local.read_local=[](void *,orchard_local_tick *) -> int { assert(false); return 0; };
        Context h{a,b,nullptr,t_u32(token-3)};
        h.mainCall=active=&h;
        h.windowCall=&h.windowState;
        clockNs=start;
        scheduled=windowJobs=fault=0;
        peerWindowSchedule(&h,token,start,open,latest);
        for (unsigned n=0;n<i;++n) {
            assert(h.windowState==2 && h.windowNext==open-(16-n)*peerStepNs);
            clockNs=h.windowNext;
            peerWindowFired(&h,nullptr);
        }
        assert(scheduled==i && windowJobs==i+1 && h.windowNext==open-(16-i)*peerStepNs);
        clockNs=h.windowNext;
        switch (f) {
        case 0: --clockNs; break;
        case 1: clockNs=latest+1; break;
        case 2: a.box.cancelled=1; break;
        case 3: b.box.cancelled=1; break;
        case 4: s.target.phase=OrchardPredictArmed; break;
        default: fault=f+1; break;
        }
        peerWindowFired(&h,nullptr);
        peerWindowFired(&h,nullptr);
        assert(h.windowState==3 && scheduled==i && windowJobs==i+1);
        active=nullptr;
    }
    // Missed slots are skipped, never queued in a burst. Overflow cannot
    // turn a long delay into a call in the past.
    for (t_u64 offset=0;offset<=open;offset+=137) {
        const t_u64 now=UINT64_MAX-offset;
        const t_u64 next=peerNextTurn(now,UINT64_MAX);
        assert((offset ? next>now : next==now) && UINT64_MAX-next<=16*peerStepNs);
        assert(!((UINT64_MAX-next)%peerStepNs));
        assert(next-now<=peerStepNs || UINT64_MAX-next==16*peerStepNs);
    }
    std::puts("Pre-guard wake: 17 turns, 204 cancellations or stale callbacks, no catch-up.");
}

// The first delayed turn uses the live fixture renewal. Inject faults
// against separate storage to leave the running MLAN prediction intact.
extern "C" void peer_window_sample(void *data,t_ptr token,t_u64 measured,t_u64 opening,t_u64 latest) {
    auto &second=*static_cast<orchard_probe *>(data);
    auto &first=*const_cast<orchard_probe *>(second.original);
    assert(!active && !locked && token==second.token && token==first.token+3);
    assert(second.prediction.target.phase==OrchardPredictWaiting);
    assert(opening==second.prediction.target.grant.slot.start_ns && opening<latest);
    const auto previous=clockNs;
    static orchard_probe a{},b{};
    unsigned queued=0,ran=0;
    for (unsigned i=0;i<36;++i) {
        a.box.cancelled=b.box.cancelled=0;
        b.prediction.target.phase=OrchardPredictWaiting;
        Context h{i?a:first,i?b:second,first.reads.owner,t_u32(first.token)};
        h.mainCall=active=&h;
        h.windowCall=&h.windowState;
        clockNs=measured;
        scheduled=windowJobs=fault=0;
        dueTicks=0;
        t_ptr tag=token;
        t_u64 start=opening,finish=latest;
        switch (i) {
        case 1: clockNs=opening; break;
        case 2: clockNs=latest; break;
        case 3: clockNs=opening-1; break;
        case 4: tag=3; break;
        case 5: tag=t_ptr(UINT32_MAX)+4; break;
        case 6: ++tag; break;
        case 7: h.mainCall=nullptr; break;
        case 8: h.windowCall=nullptr; break;
        case 9: h.windowCall=h.mainCall; break;
        case 10: clockNs=measured-1; break;
        case 11: clockNs=latest+1; break;
        case 12: start=0; break;
        case 13: finish=opening-1; break;
        case 14: finish=measured+100000000; break;
        case 15: b.prediction.target.phase=OrchardPredictRetired; break;
        default: if (i>=16 && i<=22) fault=i-10; break;
        }
        peerWindowSchedule(&h,tag,measured,start,finish);
        // A second request cannot reschedule a pending or a spent call.
        peerWindowSchedule(&h,token,measured,opening,latest);
        const bool queuedHere=i<4 || i>=23;
        assert(!scheduled && windowJobs==unsigned(queuedHere));
        if (queuedHere) {
            ++queued;
            const auto delay=opening>clockNs ? opening-clockNs : 0;
            assert(h.windowState==2 && dueTicks==uptime+delay);
        }
        clockNs=i==2 ? latest : opening;
        fault=0;
        switch (i) {
        case 3: b.prediction.target.phase=OrchardPredictOwned; break;
        case 23: --clockNs; break;
        case 24: clockNs=latest+1; break;
        case 25: b.prediction.target.phase=OrchardPredictArmed; break;
        case 26: ++h.linkGeneration; break;
        case 27: h.closing=true; break;
        case 28: b.box.cancelled=1; break;
        default: if (i>=29) fault=i-23; break;
        }
        peerWindowFired(&h,nullptr);
        peerWindowFired(&h,nullptr);
        peerWindowSchedule(&h,token,measured,opening,latest);
        assert(scheduled==unsigned(i<4) && windowJobs==unsigned(queuedHere));
        if (queuedHere) assert(h.windowState==(i<4 ? 4u : 3u));
        ran+=scheduled;
        active=nullptr;
    }
    assert(queued==17 && ran==4 && second.prediction.target.phase==OrchardPredictWaiting);
    earlyWakeFaults(token);
    clockNs=previous;
    scheduled=windowJobs=fault=0;
    std::puts("Peer wake: 4 on time, 19 refused before enqueue, 13 dropped at callback.");
}
