// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

// Disjoint from layout size comparisons and the historical geometry tag.
// These are observations, never a grant to reset, write, or start a Falcon.
enum {
    OrchardPowerReset=1, OrchardScrubCode, OrchardScrubData, OrchardScrubBoth,
    OrchardBusyCore, OrchardBusyExternal, OrchardBusyBoth, OrchardUnknownIdle,
    OrchardHaltFlag, OrchardAliasFlag, OrchardOtherControl, OrchardQuiet
};

static inline unsigned orchard_power_reason(uint32_t word) {
    if ((word&0xff03ffffu)==0x60000000u) {
        unsigned kind=(word>>18)&63;
        if (kind>=OrchardPowerReset && kind<OrchardQuiet) return kind;
    }
    if ((word&0xfffc0000u)==(0x60000000u|(OrchardQuiet<<18)) &&
        (word&511) && ((word>>9)&511)) return OrchardQuiet;
    return 0;
}
