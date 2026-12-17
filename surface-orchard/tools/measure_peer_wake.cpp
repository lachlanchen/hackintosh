// SPDX-License-Identifier: GPL-2.0-only
// User-space timing on the Intel Mac. No controller, peer or network access.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mach/mach_time.h>
#include <mach/kern_return.h>
#include "../radio/peer/PeerEndLease.h"
#include "../radio/peer/PeerTurn.hpp"

namespace {
constexpr unsigned windows=128;
enum class Plan { original, early, spaced, follow };
uint64_t denseReturn(uint64_t now,uint64_t opening) {
    if (opening>now && opening-now>localPeriodNs) return opening-localPeriodNs;
    return peerNextTurn(now,opening);
}
struct Meter {
    uint64_t delay[windows*(2*peerEarlyTurns+3)]{};
    unsigned samples=0,bracketed=0,observed=0,paired=0,followups=0;
    uint64_t longest=0,widest=0;

    void report(bool group) {
        std::sort(delay,delay+samples);
        auto us=[&](unsigned percent) { return double(delay[(samples*percent+99)/100-1])/1000.; };
        std::printf("%u user-space wakes, lateness in us: p50 %.1f, p95 %.1f, p99 %.1f, max %.1f.\n",
                    samples,us(50),us(95),us(99),us(100));
        const auto edges=windows*(group ? 2u : 1u);
        std::printf("Local edge seen %u/%u, bracketed within 1 ms %u/%u, longest observed %.1f us.\n",
                    observed,edges,bracketed,edges,double(longest)/1000.);
        if (group) std::printf("Both edges bracketed for %u/%u groups, widest duration interval %.1f us.\n",
                               paired,windows,double(widest)/1000.);
        if (group) std::printf("Both edges and a subsequent wake at least %u us later: %u/%u groups.\n",
                               unsigned(OrchardEndMarginNs/1000),followups,windows);
    }

    struct Bound {
        uint64_t lower=0,upper=0;
        bool followup=false;
        bool narrow() const { return lower && upper>lower && upper-lower<=1000000; }
    };

    bool observe(uint64_t now,uint64_t opening,uint64_t edge,bool ending,Plan plan,Bound &out) {
        const uint64_t expiry=opening+localPeriodNs;
        const uint64_t first=ending ? 65539 : 65535;
        uint64_t lower=0,upper=0;
        bool followup=false;
        if (now>=opening) return true; // Missed the whole edge.
        for (unsigned n=0;n<=peerEarlyTurns+unsigned(plan!=Plan::original) && now<opening;++n) {
            const auto due=(plan==Plan::spaced || plan==Plan::follow) ? peerReturnTurn(now,opening) :
                           plan==Plan::early && !n ? denseReturn(now,opening) : peerNextTurn(now,opening);
            const auto uptime=mach_absolute_time();
            if (due<=now || due>opening || uptime>UINT64_MAX-(due-now) ||
                mach_wait_until(uptime+(due-now))!=KERN_SUCCESS) return false;
            const auto before=mach_continuous_time();
            const auto ordinal=peerOrdinal(first,edge-localPeriodNs,now,expiry,mach_continuous_time());
            const auto after=mach_continuous_time();
            if (before<due || after<before || ordinal==UINT64_MAX) return false;
            delay[samples++]=before-due;
            now=after;
            if (ending ? now>opening+peerStepNs : now>=opening) break;
            if (ordinal==first) lower=before;
            else if (ordinal==first+1 && !upper) upper=after;
            else if (ordinal==first+1 && before>=upper && before-upper>=OrchardEndMarginNs)
                followup=true;
            if (plan==Plan::follow && now>=edge) {
                const auto next=peerFollowTurn(now,opening+peerStepNs,expiry);
                if (!next) break;
                const auto base=mach_absolute_time();
                if (base>UINT64_MAX-(next-now) || mach_wait_until(base+(next-now))!=KERN_SUCCESS)
                    return false;
                now=mach_continuous_time();
                if (now<next || samples>=sizeof(delay)/sizeof(*delay)) return false;
                delay[samples++]=now-next;
                // This wake cannot replace either boundary observation.
                followup=upper && now-upper>=OrchardEndMarginNs && peerFollowCurrent(now,next,expiry);
                break;
            }
        }
        if (now<opening) return false;
        if (lower && lower<edge && edge<=upper) {
            out={lower,upper,followup};
            ++observed;
            const auto width=upper-lower;
            longest=std::max(longest,width);
            if (width<=1000000) ++bracketed;
        }
        return true;
    }

    bool measure(unsigned index,bool group,Plan plan) {
        // The local grid is synthetic. Preserve the original phase across
        // both measured Mach wakes instead of starting a fresh timer at +4.
        const auto now=mach_continuous_time();
        if (now<localPeriodNs || now>UINT64_MAX-7*localPeriodNs) return false;
        const uint64_t opening=now+10000000;
        const uint64_t edge=opening-5*1024000-index*peerStepNs/windows;
        Bound start,end;
        if (!observe(now,opening,edge,false,Plan::original,start)) return false;
        if (!group) return true;
        const uint64_t close=edge+4*localPeriodNs;
        if (!observe(mach_continuous_time(),close+peerStepNs,close,true,plan,end)) return false;
        if (start.narrow() && end.narrow()) {
            const auto early=end.lower-start.upper,late=end.upper-start.lower;
            if (early>4*localPeriodNs || late<4*localPeriodNs) return false;
            widest=std::max(widest,late-early);
            ++paired;
            if (end.followup) ++followups;
        }
        return true;
    }
};
}

int main(int argc,char **argv) {
    mach_timebase_info_data_t scale{};
    const bool spaced=argc==2 && !std::strcmp(argv[1],"--spaced");
    const bool follow=argc==2 && !std::strcmp(argv[1],"--follow");
    const bool compare=spaced || follow || (argc==2 && !std::strcmp(argv[1],"--compare"));
    const bool group=compare || (argc==2 && !std::strcmp(argv[1],"--group"));
    if ((argc!=1 && !group) || mach_timebase_info(&scale)!=KERN_SUCCESS || !scale.numer ||
        scale.numer!=scale.denom) {
        std::fputs("Use [--group|--compare|--spaced|--follow] on an Intel Mac with one-nanosecond ticks.\n",stderr);
        return 77;
    }
    Meter current,previous;
    const auto baseline=follow ? Plan::spaced : spaced ? Plan::early : Plan::original;
    const auto candidate=follow || !compare ? Plan::follow : spaced ? Plan::spaced : Plan::early;
    for (unsigned i=0;i<windows;++i) {
        // Alternate order at each phase to share the same host load.
        if ((compare && !(i&1) && !previous.measure(i,true,baseline)) ||
            !current.measure(i,group,candidate) ||
            (compare && (i&1) && !previous.measure(i,true,baseline))) {
            std::fputs("Clock interrupted or outside the measurement window. No result.\n",stderr);
            return 77;
        }
    }
    if (compare) {
        std::puts(follow ? "Spaced closing timer:" : spaced ? "Earlier closing timer:" : "Original closing timer:");
        previous.report(true);
        std::puts(follow ? "Relative closing timer:" : spaced ? "Spaced closing timer:" : "Earlier closing timer:");
    }
    current.report(group);
    std::puts("Not kernel dispatch, radio timing or an AirDrop test.");
    return 0;
}
