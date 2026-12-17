// SPDX-License-Identifier: GPL-2.0-only
#include "PeerPhase.h"

// Two real MLAN GET/response paths; both the local ordinal source and
// station hardware are simulated. No fixture passes host slot endpoints.
static void check_phase(const orchard_aw_grant *grant,const t_u8 *schedule)
{
    static orchard_clock_pair clocks;
    orchard_clock_pair *old_pair=pair;
    const orchard_aw_state saved=adapter.orchard_aw;
    const t_u64 base=now;
    const int old_dispatch=dispatch;
    unsigned checks=0,accepted=0,rejected=0;
    for (t_u32 ppm=1;ppm<=1000;ppm+=999) for (t_u32 guard=1;guard<=4;++guard) {
        for (unsigned gap=1;gap<=1000;++gap) {
            t_u64 open=0,close=0;
            const t_u64 a=~(t_u64)0-16384,b=a+gap;
            assert(orchard_phase_bounds(a,b,guard,ppm,&open,&close)==(gap<1000));
            if (gap<1000) {
                assert(open>b+guard*1024 && close<a+16384-guard*1024 && open<close);
                assert((open-b-1-guard*1024)*1000000>=16384*ppm);
                assert((a+16384-guard*1024-close)*1000000>=16384*ppm);
            } else assert(!open && !close);
            ++checks;
        }
    }
    t_u64 v=0,w=0;
    assert(!orchard_phase_bounds(0,5,1,1,&v,&w));
    assert(!orchard_phase_bounds(8,8,1,1,&v,&w));
    assert(!orchard_phase_bounds(9,8,1,1,&v,&w));
    assert(!orchard_phase_bounds(9,10,0,1,&v,&w));
    assert(!orchard_phase_bounds(9,10,5,1,&v,&w));
    assert(!orchard_phase_bounds(9,10,1,0,&v,&w));
    assert(!orchard_phase_bounds(9,10,1,1001,&v,&w));
    assert(!orchard_phase_bounds(9,10,1,1,&v,&v));
    assert(!orchard_phase_bounds(~(t_u64)0-16383,~(t_u64)0-16382,1,1,&v,&w));
    assert(!v && !w);

    for (unsigned i=0;i<41;++i) {
        now=base;
        dispatch=i&1;
        adapter.orchard_aw=saved;
        __builtin_memset(&clocks,0,sizeof(clocks));
        pair=&clocks;
        const t_ptr token=12000+2*i;
        const t_u64 tick=i==36 ? 0xffffffffu-150 : (base+1000)/1000;
        orchard_aw_grant g=*grant;
        orchard_local_phase phase={0};
        orchard_local_tick local={.binding=g.peer,.generation=19,
            .policy=sync_setup(&adapter,&g,schedule),.ordinal=(i&2) ? 65535 : 22};
        __builtin_memcpy(local.master,g.master,6);
        const t_u64 initial=local.ordinal;
        switch (i) {
        case 8: local.generation=0; break;
        case 9: local.ordinal=~(t_u64)0; break;
        case 10: local.master[2]^=1; break;
        case 11: ++local.binding.epoch[1]; break;
        case 12: ++local.policy; break;
        case 13: pair->sequence=token; break;
        case 14: adapter.orchard_aw.latest=~(t_u64)0-1; break;
        }
        const orchard_clock_pair *prior=i==37 ? pair : old_pair;
        const t_ptr sequence=i==38 ? old_pair->sequence+1 : token;
        int ok=orchard_phase_begin(&adapter,&phase,&g,prior,pair,sequence,i%4+1,100,&local);
        if (ok) {
            now+=1000;
            exchange(&pair->io[0],token,tick,Valid);
            switch (i) {
            case 15: ++local.ordinal; break;
            case 16: ++local.generation; break;
            case 17: ++pair->sequence; break;
            case 18: pair->discard=1; break;
            }
            ok=orchard_phase_mark(&adapter,&phase,&local);
        }
        if (ok) {
            now+=299000;
            ++local.ordinal;
            switch (i) {
            case 19: --local.ordinal; break;
            case 20: ++local.ordinal; break;
            case 21: ++pair->io[0].sample.tsf_us; break;
            case 22: ++g.slot.end_ns; break;
            case 23: ++local.binding.association; break;
            case 24: assert(orchard_aw_update(&adapter,&g.peer,OrchardSyncSequence,
                                             schedule,OrchardSequenceBytes)); break;
            }
            ok=orchard_phase_mark(&adapter,&phase,&local);
        }
        if (ok) {
            now+=1000;
            exchange(&pair->io[1],token,i==39 ? ~(t_u64)0-1 :
                     tick+(i==25 ? 1000 : i==40 ? 20 : 400),Valid);
            switch (i) {
            case 26: ++local.ordinal; break;
            case 27: ++local.generation; break;
            case 28: pair->consumed=1; break;
            case 29: ++pair->io[1].sample.token; break;
            case 30: ++pair->io[0].sample.after_ns; break;
            case 31: ++adapter.orchard_aw.latest; break;
            case 32: ++g.peer.remote[4]; break;
            case 33: ++phase.country[0]; break;
            case 34: --now; break;
            case 35: phase.stamp_before=now; break;
            }
            ok=orchard_phase_mark(&adapter,&phase,&local);
        }
        assert(ok==(i<8));
        assert(!orchard_phase_mark(&adapter,&phase,&local));
        const orchard_local_aw *result=&adapter.orchard_aw.local;
        if (!ok) {
            assert(!result->revision);
            ++rejected;
            continue;
        }
        orchard_home_slot usable={0};
        assert(pair->consumed && result->counter==(t_u16)(initial+1));
        assert(result->revision==saved.latest+1 && result->policy==local.policy);
        assert(result->open_ns>now && result->close_ns>result->open_ns);
        assert(orchard_aw_slot(&adapter,result->revision,&g.peer,&usable));
        now=usable.start_ns-1;
        assert(!orchard_aw_present(&adapter,&g,result,result->revision,schedule,
                                   OrchardSequenceBytes,0,NULL));
        ++now;
        assert(orchard_aw_present(&adapter,&g,result,result->revision,schedule,
                                  OrchardSequenceBytes,0,NULL));
        assert(orchard_aw_update(&adapter,&g.peer,OrchardSyncSequence,schedule,OrchardSequenceBytes));
        assert(!result->revision);
        ++accepted;
    }
    assert(checks==8000 && accepted==8 && rejected==33);
    printf("Local phase: %u clock bounds, %u scheduled, %u rejected. Synthetic owner.\n",
           checks,accepted,rejected);
    adapter.orchard_aw=saved;
    pair=old_pair;
    now=base;
    dispatch=old_dispatch;
}
