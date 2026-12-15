// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

namespace orchard::pascal {
constexpr uint64_t vaLimit = uint64_t{1} << 40; // deliberately narrower than the CB field

inline void put32(uint8_t *dst, uint32_t x) {
    for (unsigned i = 0; i < 4; ++i) dst[i] = static_cast<uint8_t>(x >> (8*i));
}
inline void put64(uint8_t *dst, uint64_t x) {
    put32(dst,static_cast<uint32_t>(x));
    put32(dst+4,static_cast<uint32_t>(x >> 32));
}
}
