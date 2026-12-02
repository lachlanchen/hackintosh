#pragma once
#include <stdint.h>

namespace orchard {
inline bool endpoint(uint32_t id, uint32_t subsystem, uint32_t classRevision,
                     unsigned bus, unsigned slot, unsigned function) {
    return id == 0x1c2010de && subsystem == 0x00241414 && classRevision == 0x030200a1 &&
           bus == 2 && slot == 0 && function == 0;
}

inline bool reachable(uint16_t command, uint8_t pmOffset, uint16_t pmcsr) {
    // Ordinary type-0 PCI capability; PMCSR is at capability + 4.
    return command != 0xffff && (command & 2) && pmOffset >= 0x40 &&
           pmOffset <= 0xf8 && (pmOffset & 3) == 0 && (pmcsr & 3) == 0;
}

inline bool gp106(uint32_t boot0) {
    return (boot0 & 0x1ff00000) == 0x13600000;
}
}
