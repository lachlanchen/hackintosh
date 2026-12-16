// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

namespace orchard::pascal::channel::fifo {
// TOP encodes four bits, but the GP106 status array has seven entries.
constexpr uint32_t lists=7, global=0x2000, pending=1u<<20, preempt=0x2634;
constexpr uint32_t status(uint32_t route) {
    return route<lists ? 0x2284+route*8 : UINT32_MAX;
}
}
