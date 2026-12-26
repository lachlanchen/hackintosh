// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

namespace orchard::pascal::mmio {
// Control/status reads only. These patterns can carry convincing low
// flag bits. Do not apply this to firmware, encoded addresses or data.
constexpr bool readable(uint32_t word) {
    return word!=UINT32_MAX && word>>20!=0xbad && word>>16!=0xdead;
}
}
