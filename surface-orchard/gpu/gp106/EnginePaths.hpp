// SPDX-License-Identifier: MIT
#pragma once
#include "CopyStatus.hpp"
#include "EngineInventory.hpp"
#include "EngineReport.h"

namespace orchard::pascal::paths {
// One optional diagnostic word, never a power grant. Low nibbles:
// TOP reset ID present, MC enabled, PFIFO index in range, PBDMA enables.
// Then the six common path bits, GR domain known and GR domain enabled.
constexpr uint32_t version=ORCHARD_PATH_VERSION;
constexpr uint32_t memory=ORCHARD_PATH_MEMORY;
constexpr uint32_t fields[]={4,8,0x20,0x100,memory,0x20000000};
static_assert((fields[0]|fields[1]|fields[2]|fields[3]|fields[4]|fields[5])==copy::status::pathMask);
static_assert(top::copies==4 && copy::status::queues==4);

inline uint32_t common(uint32_t mc,uint32_t pb) {
    if (mc==UINT32_MAX || pb>=16) return 0;
    uint32_t result=version|(pb<<12);
    for (unsigned i=0;i<6;++i)
        if (mc&fields[i]) result|=1u<<(16+i);
    return result;
}

inline uint32_t engines(uint32_t mc,const uint32_t (&words)[top::entries],const top::Inventory &t) {
    const auto gr=top::enableMask(words,t.graphics.number);
    uint32_t result=gr ? 1u<<22 : 0;
    if (mc&gr) result|=1u<<23;
    for (unsigned i=0;i<top::copies;++i) {
        if (!(t.present&(1u<<i))) continue;
        const auto engine=t.copy[i].number;
        const auto mask=top::enableMask(words,engine);
        if (mask) result|=1u<<i;
        if (mc&mask) result|=1u<<(4+i);
        if (engine<copy::status::engines) result|=1u<<(8+i);
    }
    return result;
}

}
