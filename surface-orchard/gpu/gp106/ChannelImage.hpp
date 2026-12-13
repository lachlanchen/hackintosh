// SPDX-License-Identifier: MIT
#pragma once
#include "TrainingVM.hpp"

namespace orchard::pascal::channel {
// Offline, non-runnable layout. Instance/USERD are framebuffer offsets,
// the FIFO pointer is a GPU VA, and only table entries contain host IOVAs.
struct Slots {
    uint64_t vramBytes, instanceVram, userdPoolVram;
    unsigned capacity, channel, group, runQueue;
};
struct Mappings {
    vm::DmaPages training;
    uint64_t fifoIOVA;
};
constexpr unsigned userdBytes = 512, fifoLog2 = 8, entries = 1u << fifoLog2;
constexpr unsigned gpGet = 0x88, gpPut = 0x8c;
constexpr unsigned bindOffset = entries * 8, bindWords = 2;
constexpr uint64_t fifoVA = vm::arena.gpuBase + bytes;
static_assert(steps + 1 < entries && bindOffset + bindWords * 4 <= page);
static_assert(fifoVA < vaLimit && fifoVA >> 21 == vm::arena.gpuBase >> 21);

// Caller-owned, private host memory. This is not an array of contiguous
// physical pages and must never be copied to a device as one block.
struct Image {
    uint8_t training[vm::extent];
    uint8_t fifo[page];
    uint8_t instance[page];
    uint8_t userd[userdBytes];
    uint8_t runlist[16];
};

bool validSlots(const Slots &slots);
bool build(const Slots &slots, const Mappings &maps, uint32_t runBase, Image &out);
// Verify initial address reachability, not execution or hardware ownership.
bool trace(const Mappings &maps, uint32_t runBase, const Image &image);
}
