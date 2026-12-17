// SPDX-License-Identifier: GPL-2.0-only
#pragma once

// Nanoseconds on the continuous local clock. Both callers provide
// uint64_t before including this file, including inside the driver namespace.
static constexpr uint64_t peerStepNs=500000,localPeriodNs=16*1024000;
static constexpr unsigned peerEarlyTurns=16;

static inline uint64_t peerNextTurn(uint64_t now,uint64_t opening) {
    if (now>=opening) return opening;
    const auto slots=(opening-now-1)/peerStepNs;
    return opening-(slots>peerEarlyTurns ? peerEarlyTurns : slots)*peerStepNs;
}

static inline uint64_t peerOrdinal(uint64_t first,uint64_t edge,uint64_t last,
                                   uint64_t expires,uint64_t now) {
    if (!edge || now<edge || now<last || now>=expires) return UINT64_MAX;
    const auto elapsed=(now-edge)/localPeriodNs;
    return first<UINT64_MAX-elapsed ? first+elapsed : UINT64_MAX;
}
