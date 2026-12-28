// SPDX-License-Identifier: MIT
#pragma once
#if !defined(ORCHARD_POWER_VISIT) || !defined(ORCHARD_PMU_FENCED) || !defined(ORCHARD_POWER_DRAIN)
#error "Only the isolated, fenced GP106 status target can use this transaction"
#endif
#include "FrameProbe.hpp"

namespace orchard::pascal::frame {
// One monotonic limit across claim, open, observation and final readback.
// Expiry stops observation but cannot waive a still-owned PCI restore.
struct VisitBudget {
    BoardAudit &audit;
    uint64_t start,previous;
    bool operator()();
};

// The outer driver must retain its provider and owner and forward power
// callbacks for the entire lifetime of this one-shot object. No DMA lease,
// ROM or host allocation is needed to observe the controller.
class PowerVisit final {
    PowerDrain drain;
    alignas(8) uint64_t epoch=1;
    uint64_t releasedAt=0;
    bool claimed=false;
public:
    PowerVisit()=default;
    PowerVisit(const PowerVisit &)=delete;
    PowerVisit &operator=(const PowerVisit &)=delete;
    enum class Result { refused, interrupted, cleanupUnconfirmed, observed };
    unsigned willChange();
    void invalidate();
    // Serialized worker only, after take() reports a released sample.
    uint64_t releaseTime() const { return releasedAt; }
    [[nodiscard]] Result take(IOPCIDevice &, IOService &, pmu::Status &, uint64_t began=0, uint64_t receipt=0);
};
}
