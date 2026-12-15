// SPDX-License-Identifier: MIT
#include "ChannelImage.hpp"

namespace orchard::pascal::channel {
bool build(const Slots &slots, const Mappings &maps, uint32_t runBase, Image &out) {
    const Slots s = slots;
    const Mappings m = maps;
    if (!validSlots(s) || !m.fifoIOVA || (m.fifoIOVA & (page - 1)) ||
        m.fifoIOVA >= (1ULL << vm::dmaBits)) return false;
    for (const uint64_t address : m.training)
        if (address == m.fifoIOVA) return false;
    FifoEntry launches[steps];
    for (unsigned i = 0; i < steps; ++i)
        if (!fifoEntry(vm::arena, i, launches[i])) return false;
    if (!vm::build(m.training, runBase, out.training, sizeof(out.training))) return false;
    __builtin_memset(out.fifo,0,page);

    // Add one coherent, read-only leaf after the existing eight data pages.
    constexpr unsigned index = (fifoVA >> 12) & 511;
    put64(out.training + vm::small * page + index * 8, (m.fifoIOVA >> 4) | 0x4d);

    // The first FIFO entry binds PASCAL_COMPUTE_B on subchannel 1. The
    // immutable remaining entries reference the existing step pushbuffers.
    put32(out.fifo + bindOffset, method(0, 1));
    put32(out.fifo + bindOffset + 4, 0xc1c0);
    const uint64_t bindVA = fifoVA + bindOffset;
    put32(out.fifo, static_cast<uint32_t>(bindVA));
    put32(out.fifo + 4, static_cast<uint32_t>(bindVA >> 32) | (bindWords << 10));
    for (unsigned i = 0; i < steps; ++i) {
        const FifoEntry entry = launches[i];
        put32(out.fifo + 8 * (i + 1), entry.lo);
        put32(out.fifo + 8 * (i + 1) + 4, entry.hi);
    }

    encodeChannelControl(s,m.training[vm::root],fifoVA,out);
    return true;
}
}
