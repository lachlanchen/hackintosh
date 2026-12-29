// SPDX-License-Identifier: MIT
#pragma once
#if defined(KERNEL) || !defined(ORCHARD_HOST_PREOS) || !defined(ORCHARD_EFI_PACKING)
#error "Host comparison only"
#endif
#include "../gpu/gp106/Vbios.hpp"
#define ORCHARD_PMU_SETTLE
#define ORCHARD_PMU_LIMITS
#include "../gpu/gp106/PmuStatus.h"

namespace orchard::vbios::saved {
enum class Capacity { unknown, insufficient, fits };

// Keep the two Harvard memories separate. A larger instruction memory
// cannot compensate for a data overrun, even in the optional program.
inline Capacity compareCapacity(const CacheGeometry &g,uint32_t word,uint32_t trace) {
    if (!g.nested || !g.banks || !g.biosData || g.check!=CacheGeometry::Check::measured ||
        !orchard_power_samples(word,trace) || !orchard_power_capacity(orchard_power_reason(word)))
        return Capacity::unknown;
    const auto minCode=g.init>>16, minData=g.init&65535u;
    const auto code=g.combined>>16, data=g.combined&65535u;
    if (!minCode || !minData || code<minCode || data<minData || code>511 || data>511)
        return Capacity::unknown;
    return (word&511)>=code && ((word>>9)&511)>=data ? Capacity::fits : Capacity::insufficient;
}
}
