// SPDX-License-Identifier: MIT
#pragma once
#include "ChannelControl.hpp"

namespace orchard::pascal::channel::pramin {
constexpr uint32_t selector=0x1700, data=0x700000;
constexpr uint64_t span=1u<<20;
static_assert(page==4096 && userdBytes==512 && __BYTE_ORDER__==__ORDER_LITTLE_ENDIAN__);

// Device-local memory only. BAR0 encodes the MiB-aligned base in
// bits 39:16 and addresses the low 20 bits through the data aperture.
constexpr uint32_t window(uint64_t vram) { return uint32_t((vram&~(span-1))>>16); }
constexpr uint64_t aperturePage(uint64_t vram) { return data+(vram&(span-page)); }
}
