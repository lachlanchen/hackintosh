// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

namespace orchard::pascal::copy::flush {
// GP106 flush engine. A framebuffer barrier orders prior writes into L2.
// Dirty writeback is separate; neither operation invalidates system lines.
constexpr uint32_t base=0x70000, framebuffer=0, dirty=0x10, request=1;
constexpr unsigned samples=100, delayUs=5;
enum class State { empty, busy, invalid };
constexpr State state(uint32_t value) {
    return value&~3u ? State::invalid : value ? State::busy : State::empty;
}
}
