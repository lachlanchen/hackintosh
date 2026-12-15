// SPDX-License-Identifier: MIT
#pragma once
#include "RadioTrial.hpp"
#ifdef KERNEL
#include <IOKit/IODMACommand.h>
#endif

namespace orchard::radio {
// Read the device view, not the CPU pointer. A repeated query starts at
// zero, including after synchronize() or checkout from the receive pool.
inline uint64_t stationSpan(IODMACommand *dma, uint32_t size) {
    if (!dma || !size) return 0;
    UInt64 offset = 0;
    UInt32 count = 1;
    IODMACommand::Segment64 raw{};
    if (dma->gen64IOVMSegments(&offset, &raw, &count) != kIOReturnSuccess) return 0;
    const Segment span{raw.fIOVMAddr, raw.fLength, offset, count};
    return span.valid(size) ? span.address : 0;
}

inline bool stationDirection(uint32_t mapped, uint32_t requested, bool outbound) {
    const uint32_t needed = outbound ? 1 : 2;
    return (!mapped || mapped == needed) && (!requested || requested == needed);
}
}
