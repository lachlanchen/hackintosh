// SPDX-License-Identifier: MIT
#pragma once
#include "GrContext.hpp"

namespace orchard::pascal::gr {
// Frozen readback records, not a register access API. The owner must supply
// independent captures from one quiescent, powered GP106 generation.
struct Field { uint32_t key, value; };
constexpr unsigned sampleFields = 1 + maxGPC * (1 + ppcs);
struct Sample {
    uint64_t generation, ordinal;
    uint32_t boot0, count;
    Field fields[sampleFields];
};

constexpr unsigned maxUnits = maxGPC * maxTPC;
constexpr unsigned distributionFields = 3 * maxUnits + 8 + 22 + 8 + 3 + (maxUnits+3)/4 + 16;
struct Distribution {
    uint64_t generation, ordinal;
    Topology topology;
    unsigned count;
    Field fields[distributionFields];
};

// Materialize or compare an offline image. Never replay it as a command list.
// Failure leaves the caller's destination unchanged.
bool distribution(const Sample &first, const Sample &second, Distribution &out);
bool consistent(const Sample &first, const Sample &second, const Distribution &image);
}
