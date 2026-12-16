// SPDX-License-Identifier: MIT
#pragma once
#include "BootLimits.h"

/* Read-only summary, NOT a register value. The highest nibble holds the
 * finding. Keep it below 8 to survive 32-bit signed registry transport. */
enum { OrchardPmuReset=1, OrchardPmuOccupied, OrchardPmuSmall, OrchardPmuFits };

static inline int orchard_pmu_report(uint32_t word,uint32_t init,uint32_t both,int preos) {
    if (!orchard_boot_blocks(init,both,preos) || (word&0x0e00fe00u)) return 0;
    const unsigned status=word>>28,imem=(word>>16)&511,dmem=word&511;
    if (status==OrchardPmuReset || status==OrchardPmuOccupied) return !imem && !dmem;
    if (!imem || !dmem) return 0;
    const uint32_t need=preos ? both : init;
    const int fits=imem>=(need>>16) && dmem>=(need&65535);
    return status==(fits ? OrchardPmuFits : OrchardPmuSmall);
}
