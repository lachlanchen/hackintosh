// SPDX-License-Identifier: GPL-2.0-only
// User-space timing on the Intel Mac. No controller, peer or network access.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <mach/mach_time.h>
#include <mach/kern_return.h>
#include "../radio/peer/PeerTurn.hpp"

namespace {
constexpr unsigned windows=128;
uint64_t delay[windows*(peerEarlyTurns+1)]{};
unsigned samples=0,bracketed=0,observed=0;
uint64_t longest=0;

bool measure(unsigned index) {
    // Vary the phase between the local edge and the wakeup grid. The
    // schedule is synthetic. Time and actual wakeup latency are measured.
    uint64_t now=mach_continuous_time();
    if (now<localPeriodNs || now>UINT64_MAX-2*localPeriodNs) return false;
    const uint64_t opening=now+10000000,expiry=opening+localPeriodNs;
    const uint64_t edge=opening-5*1024000-index*peerStepNs/windows;
    uint64_t lower=0,upper=0;
    for (unsigned n=0;n<=peerEarlyTurns && now<opening;++n) {
        const auto due=peerNextTurn(now,opening);
        const auto uptime=mach_absolute_time();
        if (due<=now || due>opening || uptime>UINT64_MAX-(due-now) ||
            mach_wait_until(uptime+(due-now))!=KERN_SUCCESS) return false;
        const auto before=mach_continuous_time();
        const auto ordinal=peerOrdinal(65535,edge-localPeriodNs,now,expiry,mach_continuous_time());
        const auto after=mach_continuous_time();
        if (before<due || after<before || ordinal==UINT64_MAX) return false;
        delay[samples++]=before-due;
        now=after;
        if (now>=opening) break;
        if (ordinal==65535) lower=before;
        else if (ordinal==65536 && !upper) upper=after;
    }
    if (now<opening) return false;
    if (lower && lower<edge && edge<=upper) {
        ++observed;
        const auto width=upper-lower;
        longest=std::max(longest,width);
        if (width<=1000000) ++bracketed;
    }
    return true;
}
}

int main(int argc,char **) {
    mach_timebase_info_data_t scale{};
    if (argc!=1 || mach_timebase_info(&scale)!=KERN_SUCCESS || !scale.numer ||
        scale.numer!=scale.denom) {
        std::fputs("Use without arguments on an Intel Mac with one-nanosecond ticks.\n",stderr);
        return 77;
    }
    for (unsigned i=0;i<windows;++i) {
        if (!measure(i)) {
            std::fputs("Clock interrupted or outside the measurement window. No result.\n",stderr);
            return 77;
        }
    }
    std::sort(delay,delay+samples);
    auto us=[](unsigned percent) { return double(delay[(samples*percent+99)/100-1])/1000.; };
    std::printf("%u user-space wakes, lateness in us: p50 %.1f, p95 %.1f, p99 %.1f, max %.1f.\n",
                samples,us(50),us(95),us(99),us(100));
    std::printf("Local edge seen %u/%u, bracketed within 1 ms %u/%u, longest observed %.1f us.\n",
                observed,windows,bracketed,windows,double(longest)/1000.);
    std::puts("Not kernel dispatch, radio timing or an AirDrop test.");
    return 0;
}
