// SPDX-License-Identifier: MIT
#pragma once
#include "ChannelImage.hpp"

namespace orchard::pascal::gr {
// GP104-family capacities, not a topology observation. Fill only from an
// engine-specific snapshot: the TPC count and three PPC maps must agree.
constexpr unsigned maxGPC = 6, maxTPC = 5, ppcs = 3;
struct Topology {
    unsigned gpcs;
    unsigned count[maxGPC];
    unsigned mask[maxGPC][ppcs];
};
struct Requirements {
    unsigned attribBytes, patchPairs;
};
constexpr unsigned poolBytes = 0x20000, bundleBytes = 0x3000;
constexpr unsigned maxContext = 16 * 1024 * 1024; // local bound, not a FECS size

// These are distinct privileged GPU virtual regions, not host addresses.
struct Region { uint64_t va, extent; };
struct Layout { Region pagePool, bundle, attrib, patch; };
using PatchPage = uint8_t[page];

bool requirements(const Topology &, Requirements &);
bool encode(const Topology &, const Layout &, PatchPage &);
bool verify(const Topology &, const Layout &, const PatchPage &);

// Host serializer only. The caller owns an independent firmware context
// template. Structural checks cannot establish its origin or authenticity.
struct Template {
    const uint8_t *data;
    size_t bytes, discoveredBytes;
};
bool specialize(const Topology &, const Layout &, const PatchPage &, Template,
                uint8_t *output, size_t capacity);
}
