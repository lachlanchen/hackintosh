// SPDX-License-Identifier: MIT
#pragma once
#if !defined(ORCHARD_RESIDENT_WINDOW) || !defined(ORCHARD_UPLOAD_PORT)
#error "Only for the pinned GP106 queue"
#endif
#include "FifoRegisters.hpp"
#include "QueueBacking.hpp"

namespace orchard::pascal::channel::resident {
// GP106 PFIFO: bit 15 is context switch in progress, not ENGINE_BUSY.
// ID_TYPE selects the channel or the channel group independently at each end.
constexpr uint32_t fault=1u<<30, engineBusy=1u<<31, switching=1u<<15;
constexpr uint32_t runlistEvent=1u<<30;
constexpr uint32_t interrupt=0x2100,mmu=0x259c,pbdma=0x25a0,graphics=0x400100;
constexpr bool executing(uint32_t engine,uint32_t gr) {
    return (engine&(switching|engineBusy)) || (gr&1);
}
constexpr bool ours(uint32_t raw,unsigned channel,unsigned group) {
    return (raw&0xfff)==((raw&0x1000) ? group : channel);
}

// No other channel shares this experiment. During a switch the two IDs
// have different validity rules. Ignore fields not valid in this state.
constexpr bool context(uint32_t raw,unsigned channel,unsigned group) {
    if (channel>=fifo::channels || group>=fifo::channels ||
        !mmio::readable(raw) || (raw&fault)) return false;
    switch ((raw>>13)&7) {
        case 0: return !(raw&engineBusy);
        case 1:
        case 6: return ours(raw,channel,group);
        case 5: return ours(raw>>16,channel,group);
        case 7: return ours(raw,channel,group) && ours(raw>>16,channel,group);
        default: return false;
    }
}
}
