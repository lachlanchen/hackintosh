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

// One early callback after a long wait. Reserve the half-ms grid for
// the last three ms; the closing edge is one step before the target.
static inline uint64_t peerReturnTurn(uint64_t now,uint64_t opening) {
    if (now>=opening) return opening;
    const auto left=opening-now;
    if (left>localPeriodNs) return opening-localPeriodNs;
    if (left>peerEarlyTurns*peerStepNs) return opening-peerEarlyTurns*peerStepNs;
    if (left>6*peerStepNs) return opening-6*peerStepNs;
    return peerNextTurn(now,opening);
}

// Replace the last fixed wake with one relative to the observed turn.
// This is only an opportunity to issue a command, not a later deadline
// for observing the edge. It may never extend the controller's lease.
static inline uint64_t peerFollowTurn(uint64_t now,uint64_t latest,uint64_t expires) {
    if (latest<2*peerStepNs || now<latest-2*peerStepNs || now>latest ||
        now>=expires || expires-now<=peerStepNs) return 0;
    return now+peerStepNs;
}

static inline bool peerFollowCurrent(uint64_t now,uint64_t due,uint64_t expires) {
    return due && now>=due && now<expires && now-due<=3*peerStepNs;
}

static inline uint64_t peerOrdinal(uint64_t first,uint64_t edge,uint64_t last,
                                   uint64_t expires,uint64_t now) {
    if (!edge || now<edge || now<last || now>=expires) return UINT64_MAX;
    const auto elapsed=(now-edge)/localPeriodNs;
    return first<UINT64_MAX-elapsed ? first+elapsed : UINT64_MAX;
}
