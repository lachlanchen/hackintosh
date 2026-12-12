// SPDX-License-Identifier: MIT
#include "ChannelImage.hpp"

namespace orchard::pascal::channel {
static bool validSlots(const Slots &s) {
    // Bound the experiment to the low 12-bit subset of the hardware IDs.
    if (!s.capacity || s.capacity > 4096 || s.channel >= s.capacity ||
        s.group >= s.capacity || s.runQueue > 1 || !s.vramBytes ||
        s.vramBytes > vaLimit || !s.instanceVram || !s.userdPoolVram ||
        s.instanceVram >= s.vramBytes || s.userdPoolVram >= s.vramBytes ||
        ((s.vramBytes | s.instanceVram | s.userdPoolVram) & (page - 1)))
        return false;
    const uint64_t poolEnd = s.userdPoolVram + userdBytes * s.capacity;
    const uint64_t instanceEnd = s.instanceVram + page;
    return poolEnd <= s.vramBytes && instanceEnd <= s.vramBytes &&
           (poolEnd <= s.instanceVram || instanceEnd <= s.userdPoolVram);
}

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
    for (unsigned i = 0; i < page; ++i) out.instance[i] = out.fifo[i] = 0;
    for (auto &b : out.userd) b = 0;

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

    // C06F, one unprivileged channel and one device. Do not bind a graphics
    // context: no authenticated GR context or instance allocation exists.
    auto ram = out.instance;
    put64(ram + 0x08, s.userdPoolVram + s.channel * userdBytes);
    put32(ram + 0x10, 0xface);
    put32(ram + 0x30, 0xfffff902);
    put64(ram + 0x48, fifoVA | (uint64_t{fifoLog2} << 48));
    put32(ram + 0x84, 0x20400000);
    put32(ram + 0x94, 0x30000001);
    put32(ram + 0x9c, 0x100);
    put32(ram + 0xac, 0x1f);
    put32(ram + 0xb8, 0xf8000000);
    put32(ram + 0xe8, s.channel);
    put32(ram + 0xf8, 0x10003080);
    put32(ram + 0xfc, 0x10000010);
    // V2 page directory, 64 KiB large pages, coherent host, no replay.
    put64(ram + 0x200, m.training[vm::root] | 0xc06);
    put64(ram + 0x208, vaLimit - 1);
    put32(out.runlist, (1u << 26) | (128u << 18) | (3u << 14) | (1u << 13) | s.group);
    put32(out.runlist + 4, 0);
    put32(out.runlist + 8, s.channel | (s.runQueue << 14));
    put32(out.runlist + 12, static_cast<uint32_t>(s.instanceVram >> 12));
    return true;
}
}
