// SPDX-License-Identifier: MIT
#pragma once
#include "TrainingLayout.hpp"
#include "PascalWords.hpp"

namespace orchard::pascal::channel {
// CCSR and PFIFO use 28-bit page numbers. USERD has the same 40-bit
// ceiling but encodes the target in its low bits, not the page field.
enum class Target : uint8_t { video=0, coherent=2 };
constexpr uint32_t pageWord(Target target,uint64_t address) {
    return address && address<vaLimit && !(address&(page-1)) &&
        (target==Target::video || target==Target::coherent)
        ? (uint32_t(target)<<28)|uint32_t(address>>12) : UINT32_MAX;
}

// Offline, non-runnable layout. Instance/USERD are framebuffer offsets,
// the FIFO pointer is a GPU VA, and only table entries contain host IOVAs.
struct Slots {
    uint64_t vramBytes, instanceVram, userdPoolVram;
    unsigned capacity, channel, group, runQueue;
};
constexpr unsigned userdBytes = 512, fifoLog2 = 8, entries = 1u << fifoLog2;
constexpr unsigned gpGet = 0x88, gpPut = 0x8c;
constexpr unsigned bindOffset = entries * 8, bindWords = 2;

inline bool validSlots(const Slots &s) {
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

// The caller validates the channel slots and page addresses. The two
// images share only the fixed, unprivileged channel and runlist format.
template<class Storage>
inline void encodeChannelControl(const Slots &s,uint64_t directory,uint64_t fifoVA,Storage &out,
                                 uint64_t coherentUserd=0) {
    static_assert(sizeof(out.instance)==page && sizeof(out.userd)==userdBytes &&
                  sizeof(out.runlist)==16);
    __builtin_memset(out.instance,0,page);
    __builtin_memset(out.userd,0,userdBytes);
    // C06F, one unprivileged channel and one device. Do not bind a graphics
    // context: no authenticated GR context or instance allocation exists.
    auto ram = out.instance;
    put64(ram + 0x08, coherentUserd ? coherentUserd|uint64_t(Target::coherent) :
                                     s.userdPoolVram + s.channel * userdBytes);
    // The host-only copy profile follows GP106's nvgpu HAL (C06F
    // signature and default retry, no acquire method in the stream).
    // Never mix those settings with the Nouveau VRAM image.
    put32(ram + 0x10, coherentUserd ? 0xc06f : 0xface);
    put32(ram + 0x30, coherentUserd ? 0x102 : 0xfffff902);
    put64(ram + 0x48, fifoVA | (uint64_t{fifoLog2} << 48));
    put32(ram + 0x84, 0x20400000);
    put32(ram + 0x94, 0x30000001);
    put32(ram + 0x9c, 0x100);
    put32(ram + 0xac, 0x1f);
    if (!coherentUserd) put32(ram + 0xb8, 0xf8000000);
    put32(ram + 0xe8, s.channel);
    put32(ram + 0xf8, 0x10003080);
    if (!coherentUserd) put32(ram + 0xfc, 0x10000010);
    // V2 page directory, 64 KiB large pages, coherent host, no replay.
    put64(ram + 0x200, directory | 0xc06);
    put64(ram + 0x208, vaLimit - (coherentUserd ? page : 1));
    put32(out.runlist, (1u << 26) | (128u << 18) | (3u << 14) | (1u << 13) | s.group);
    put32(out.runlist + 4, 0);
    put32(out.runlist + 8, s.channel | (s.runQueue << 14));
    // nvgpu's GP106 channel entry has a reserved second word. Never
    // truncate an IOVA into the alternative Nouveau VRAM layout.
    put32(out.runlist + 12, coherentUserd ? 0 : static_cast<uint32_t>(s.instanceVram >> 12));
}
}
