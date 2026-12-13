// SPDX-License-Identifier: MIT
#pragma once
#include "Firmware.hpp"

namespace orchard::pascal::gr::program {
using ::orchard::firmware::Bytes;

// Caller-owned, immutable and independently pinned as whole files. These
// four table phases are NOT a complete engine startup. Real initialization
// and FECS bind, routing and timeout restoration must interleave with them.
struct Tables { Bytes noncontext, context, bundle, methods; };
enum class Phase : uint32_t { engine, bound, bundle, emptyVeid, methods };
enum class Action : uint32_t { store, idle, waitClear };
struct Step {
    Phase phase;
    Action action;
    uint32_t offset, value; // waitClear uses a mask; idle has no argument.
};
constexpr size_t steps = 4740;
struct Plan { Step events[steps]; };

// Off-stack destination. Never turns data into pointers or performs I/O.
// Structural checks do not replace authentication or a qualified owner.
bool encode(const Tables &, Plan &);
bool matches(const Tables &, const Plan &);
}
