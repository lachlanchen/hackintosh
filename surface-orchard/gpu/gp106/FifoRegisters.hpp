// SPDX-License-Identifier: MIT
#pragma once
#include "StatusWord.hpp"

namespace orchard::pascal::channel::fifo {
// TOP encodes four bits, but the GP106 status array has seven entries.
constexpr uint32_t lists=7, global=0x2000, pending=1u<<20, preempt=0x2634;
using mmio::readable;
constexpr bool complete(uint32_t word) { return readable(word) && !(word&pending); }
constexpr uint32_t enable=0x400, disable=0x800, reload=0x100;
constexpr bool channelState(uint32_t word,bool enabled) {
    // SET, CLR and FORCE_CTX_RELOAD are requests, not state to play back.
    return readable(word) && !(word&(enable|disable|reload)) && bool(word&1)==enabled;
}
constexpr uint32_t status(uint32_t route) {
    return route<lists ? 0x2284+route*8 : UINT32_MAX;
}
constexpr uint32_t channels=4096, slotBase=0x800000, slotBytes=8, perPage=4096/slotBytes;
constexpr uint32_t slot(uint32_t id) {
    return id<channels ? slotBase+id*slotBytes : UINT32_MAX;
}
constexpr uint32_t slotPage(uint32_t id) {
    return id<channels ? slot(id)&~4095u : UINT32_MAX;
}
}
