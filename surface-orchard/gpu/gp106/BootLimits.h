// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

/* Host report format, not the raw PMU register. Each half counts 256-byte
 * blocks. DEVINIT has distinct boot and secure code, each one block or more. */
static inline int orchard_boot_blocks(uint32_t init,uint32_t both,int preos) {
    const uint32_t i=init>>16,d=init&65535;
    if (i<2 || i>256 || !d || d>256) return 0;
    if (!preos) return !both;
    const uint32_t ci=both>>16,cd=both&65535;
    return ci>=i && ci<=256 && cd>=d && cd<=256;
}
