// SPDX-License-Identifier: GPL-2.0-only
#include "PeerCrossTime.h"

static void cross_cases(const orchard_peer_binding *link)
{
    static orchard_clock_pair measurements[6];
    t_u64 cases=0;
    for (unsigned i=0;i<6;++i) {
        dispatch=i&1;
        pair=&measurements[i];
        const t_ptr tag=8192+2*i;
        now+=1000000;
        const t_u64 start=now,tsf=now/1000;
        exchange(&pair->io[0],tag,tsf,Valid);
        /* Synthetic independent station receipts on either side of a
         * synthetic action. The host envelopes include the real times. */
        const t_u64 period=i==1 ? (t_u64)1<<32 : i==2 ? ((t_u64)1<<32)*1000 : 0;
        const t_u64 origin=period ? period*3 : (t_u64)1<<47;
        const t_u64 xphase=period ? period-270000 : origin-270000;
        const t_u64 yphase=period ? 250000 : origin+250000;
        orchard_cross_event x={*link,1,7,period*2,start+220000,start+240000,
                              {xphase-1000,xphase+1000,period}};
        orchard_cross_event y={*link,2,7,period*3,start+740000,start+760000,
                              {yphase-1000,yphase+1000,period}};
        orchard_rx_latch l={0},r={0};
        assert(!orchard_cross_consume(&adapter,link,pair,&x,&y,100,&l,&r,MFALSE));
        assert(!pair->consumed && !pair->discard);
        now=start+1000000;
        exchange(&pair->io[1],tag,tsf+1000,Valid);
        const orchard_clock_sample *a=&pair->io[0].sample,*b=&pair->io[1].sample;
        t_u64 low=31,high=49;
        assert(!orchard_cross_interval(a,b,x.before_ns,x.after_ns,100,&low,&low));
        assert(!orchard_cross_interval(a,b,x.after_ns,x.before_ns,100,&low,&high));
        orchard_clock_sample far=*b;
        far.before_ns+=1000000;
        far.after_ns+=1000000;
        far.tsf_us+=1000;
        assert(!orchard_cross_interval(a,&far,x.before_ns,x.before_ns+1000000,100,&low,&high));
        assert(low==31 && high==49);
        assert(orchard_cross_interval(a,b,x.before_ns,x.after_ns,100,&low,&high));
        assert(low<=tsf+220 && high>=tsf+240 && high-low<=1000);
        for (unsigned bad=0;bad<30;++bad) {
            orchard_clock_sample u=*a,v=*b;
            orchard_cross_event p=x,q=y;
            t_u32 ppm=100;
            switch (bad) {
            case 0: ++u.epoch; break;
            case 1: ++v.association; break;
            case 2: ++v.bssid[5]; break;
            case 3: ++q.binding.epoch[1]; break;
            case 4: ++p.binding.remote[5]; break;
            case 5: ++p.binding.channel; break;
            case 6: ++p.generation; break;
            case 7: p.generation=q.generation=0; break;
            case 8: v.tsf_us=u.tsf_us; break;
            case 9: v.tsf_us+=10000; break;
            case 10: q.serial=p.serial; break;
            case 11: q.stamp.period_ns++; break;
            case 12: q.era_ns++; break;
            case 13: q.era_ns=~(t_u64)0; break;
            case 14: q.before_ns=p.after_ns; break;
            case 15: p.before_ns=u.after_ns; break;
            case 16: q.after_ns=v.before_ns; break;
            case 17: p.stamp.early_ns=p.stamp.late_ns; break;
            case 18: ++v.channel; break;
            case 19: ppm=1001; break;
            case 20: ppm=0; break;
            case 21: v.after_ns=~(t_u64)0; break;
            case 22: v.tsf_us=~(t_u64)0; break;
            case 23: v.token=u.token; break;
            case 24: u.request=&pair->io[0].request; break;
            case 25: v.result=&pair->io[1].result; break;
            case 26: q.stamp.early_ns+=500000; q.stamp.late_ns+=500000; break;
            case 27: p.stamp.late_ns=p.stamp.early_ns+1000001; break;
            case 28: p.before_ns=p.after_ns; break;
            case 29: p.stamp.period_ns=q.stamp.period_ns=99; break;
            }
            assert(!orchard_cross_pair(&adapter,link,&u,&v,&p,&q,ppm,&l,&r));
            assert(!l.device_ns && !r.device_ns);
        }
        if (i>=3) {
            if (i==3) pair->discard=1;
            if (i==4) ++x.binding.association;
            if (i==5) ++pair->io[1].sample.token;
            assert(!orchard_cross_consume(&adapter,link,pair,&x,&y,100,&l,&r,MFALSE));
            assert(!l.device_ns && !r.device_ns && pair->consumed==(i!=3));
            continue;
        }
        for (unsigned ppm=1;ppm<=1000;++ppm) {
            assert(orchard_cross_pair(&adapter,link,a,b,&x,&y,ppm,&l,&r));
            for (unsigned j=0;j<=400;++j) {
                const t_u64 d=(period ? period : origin)+j*1000-200000;
                orchard_rx_stamp stamp={d-1000,d+1000,period};
                if (period && stamp.early_ns>period) {
                    stamp.early_ns-=period;
                    stamp.late_ns-=period;
                }
                t_u64 low=0,high=0;
                assert(orchard_rx_bounds(stamp,&l,&r,link,ppm,&low,&high));
                assert(low<=tsf+300+j && high>=tsf+300+j && high-low<=1000);
                ++cases;
            }
        }
        assert(orchard_cross_consume(&adapter,link,pair,&x,&y,100,&l,&r,MFALSE));
        assert(pair->consumed && !orchard_cross_consume(&adapter,link,pair,&x,&y,100,&l,&r,MFALSE));
    }
    assert(cases==1203000);
    pair=NULL;
    dispatch=0;
    puts("RX clocks: 1203000 bounded projections, 180 rejected pairs, two narrow wraps, six MLAN pairs.");
}
