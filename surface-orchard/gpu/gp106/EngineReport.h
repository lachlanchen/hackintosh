// SPDX-License-Identifier: MIT
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define ORCHARD_PATH_VERSION 0xa1000000u
#define ORCHARD_PATH_MEMORY 0x00100000u
// IOCFUnserialize returns a signed CFNumber. Preserve the unsigned high
// bit in both the path summary and the firmware version across that ABI.
#define ORCHARD_WORD_PROPERTY_BITS 64

static inline bool orchard_paths_valid(uint32_t word,unsigned present) {
    const unsigned domains=word&15,powered=(word>>4)&15,inRange=(word>>8)&15;
    return (word&0xff000000)==ORCHARD_PATH_VERSION && present<16 &&
        !((domains|inRange)&~present) && !(powered&~domains) &&
        ((word>>22)&3)!=2 && (present ? (word&ORCHARD_PATH_MEMORY)!=0 : !(word&(3u<<22)));
}
