// SPDX-License-Identifier: MIT
#pragma once
#include "GrDistribution.hpp"

namespace orchard::pascal::gr {
// One explicitly reserved framebuffer extent, never a CPU or GPU VA.
struct Reservation { uint64_t offset, bytes; };
struct Workspace {
    Layout buffers;
    Region context;
    unsigned tables;
    size_t bytes;
};
// Keep this evidence frozen and outside the buffers used for construction.
struct Routing {
    Sample first, second;
    Distribution image;
};
struct Input {
    const Routing *routing;
    uint64_t generation;
    channel::Slots slots;
    channel::Mappings maps;
    uint32_t tag;
    Reservation reservation;
    Template golden;
};
// The baseline training channel is preserved. Only two replacement pages
// are required to reference the separate, privileged GR workspace.
struct Overlay { uint8_t instance[page], pd0[page]; };

bool workspace(const Topology &, size_t contextBytes, Workspace &);
// Caller-owned, disjoint CPU buffers. Discard all partial output on failure.
bool compose(const Input &, channel::Image &base, Overlay &, uint8_t *mirror, size_t capacity);
// Inspect a frozen image via the GPU page walk. Does not authorize a launch.
bool inspect(const Input &, const channel::Image &, const Overlay &, const uint8_t *, size_t);
}
