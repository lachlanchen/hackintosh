// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>
#if defined(ORCHARD_PMU_LINES) && (!defined(ORCHARD_PMU_LIMITS) || !defined(ORCHARD_PMU_SETTLE))
#error "Local interrupt observations require the bounded capacity-only build"
#endif

// Disjoint from layout size comparisons and the historical geometry tag.
// These are observations, never a grant to reset, write, or start a Falcon.
enum {
    OrchardPowerReset=1, OrchardScrubCode, OrchardScrubData, OrchardScrubBoth,
    OrchardBusyCore, OrchardBusyExternal, OrchardBusyBoth, OrchardUnknownIdle,
    OrchardHaltFlag, OrchardAliasFlag, OrchardOtherControl, OrchardQuiet,
#ifdef ORCHARD_PMU_LIMITS
    OrchardHaltClear, OrchardHaltPending, OrchardHaltOther
#endif
};

#ifdef ORCHARD_PMU_LIMITS
#ifndef ORCHARD_PMU_SETTLE
#error "Limits requires the bounded scrub observer"
#endif
static inline unsigned orchard_power_capacity(unsigned kind) {
    return kind==OrchardQuiet || kind==OrchardHaltClear || kind==OrchardHaltPending;
}

static inline unsigned orchard_power_reason(uint32_t word) {
    if ((word>>24)!=0x60) return 0;
    const unsigned kind=(word>>18)&63;
    if (!(word&0x3ffff)) {
        if (kind==OrchardHaltOther) return kind;
        if (kind==OrchardHaltFlag) return 0;
        return kind>=OrchardPowerReset && kind<OrchardQuiet ? kind : 0;
    }
    return orchard_power_capacity(kind) && (word&511) && ((word>>9)&511) ? kind : 0;
}

#ifdef ORCHARD_PMU_LINES
#define ORCHARD_POWER_POLICY "state-v14"
#define ORCHARD_POWER_BUDGET "one-lines-v1"
#define ORCHARD_TRACE_TAG 0x40000000u
enum { OrchardLinesChecked=1u<<28, OrchardLocalMask=1u<<26, OrchardExternalError=1u<<27 };
#else
#define ORCHARD_POWER_POLICY "state-v13"
#define ORCHARD_POWER_BUDGET "one-limits-v1"
#define ORCHARD_TRACE_TAG 0x38000000u
#endif
#else
static inline unsigned orchard_power_reason(uint32_t word) {
    if ((word&0xff03ffffu)==0x60000000u) {
        unsigned kind=(word>>18)&63;
        if (kind>=OrchardPowerReset && kind<OrchardQuiet) return kind;
    }
    if ((word&0xfffc0000u)==(0x60000000u|(OrchardQuiet<<18)) &&
        (word&511) && ((word>>9)&511)) return OrchardQuiet;
    return 0;
}

#ifdef ORCHARD_PMU_SETTLE
#define ORCHARD_POWER_POLICY "state-v12"
#define ORCHARD_POWER_BUDGET "one-settle-v1"
#define ORCHARD_TRACE_TAG 0x34000000u
#endif
#endif

#ifdef ORCHARD_PMU_SETTLE
static inline unsigned orchard_scrubbing(unsigned kind) {
    return kind>=OrchardScrubCode && kind<=OrchardScrubBoth;
}

// The final reason is in the existing status word. Keep the earlier
// reasons and separation (microseconds) distinct from the capacity bits.
static inline unsigned orchard_power_samples(uint32_t word,uint32_t trace) {
    const unsigned final=orchard_power_reason(word);
    const unsigned first=trace&15, middle=(trace>>4)&15, us=(trace>>8)&0x3ffff;
#ifdef ORCHARD_PMU_LINES
    // Only the no-IRQ path can return either flag. Never decode a
    // missing measurement as an empty mask and clear error status.
    const uint32_t flags=final==OrchardHaltClear ?
        OrchardLinesChecked|(trace&(OrchardLocalMask|OrchardExternalError)) : 0;
    if ((trace&0xfc000000u)!=(ORCHARD_TRACE_TAG|flags) || !final || us>=250000) return 0;
#else
    if ((trace&0xfc000000u)!=ORCHARD_TRACE_TAG || !final || us>=250000) return 0;
#endif
    if (!orchard_scrubbing(first)) return first==final && !us && !middle ? 1 : 0;
    if (final==OrchardPowerReset || us<1000) return 0;
    if (!middle) return !orchard_scrubbing(final) ? 2 : 0;
    if (us<10000 || !orchard_scrubbing(middle) ||
        (first!=OrchardScrubBoth && middle!=first) ||
        (middle!=OrchardScrubBoth && orchard_scrubbing(final) && final!=middle)) return 0;
    return 3;
}
#endif
