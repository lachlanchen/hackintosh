// SPDX-License-Identifier: MIT
#pragma once
#include "GrProgram.hpp"
#include "GrWorkspace.hpp"

namespace orchard::pascal::gr::bound {
// The MC gate is an owner operation, not a raw register number. A masked
// update must preserve every other bit. Timeout restoration uses the
// value saved after the context table, not one sampled at startup.
enum class Kind : uint32_t { store, idle, waitClear, modify, mcGate, saveAndClear };
struct Op { Kind kind; uint32_t key, mask, value; };
struct Source {
    const program::Tables *tables;
    const program::Plan *program;
    const Routing *routing;
    const PatchPage *patch;
    uint64_t generation;
    uint32_t bytes, timeout;
};

// Borrow immutable storage until the last next() call. No transport,
// no spin wait and no assumption that the device ran any operation.
class Sequence {
public:
    bool start(const Source &);
    bool next(Op &);
    unsigned count() const { return count_; }
    bool exhausted() const { return count_ && at_==count_; }
private:
    Source source_{};
    unsigned pairs_=0, routes_=0, at_=0, count_=0;
};
}
