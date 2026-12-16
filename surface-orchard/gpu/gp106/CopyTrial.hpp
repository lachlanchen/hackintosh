// SPDX-License-Identifier: MIT
#pragma once
#include "ChannelControl.hpp"

namespace orchard::pascal::copy {
// Independent address space. No CUDA program, writable page table,
// arbitrary method stream or caller-selected VA is part of the transfer.
enum Piece : unsigned { source, destination, fence, ring, root, level2, level1, level0, small, pages };
constexpr unsigned rows=3, width=1024, readOffset=128, writeOffset=256;
// GP106's shared GP10B code masks the PDB high word to 8 bits and
// the small-page table number to 32. Use the tighter bound throughout.
constexpr unsigned systemDataBits=40;
static_assert(page==4096 && systemDataBits<=vm::dmaBits);
constexpr unsigned readPitch=1088, writePitch=1152, releaseOffset=128, transferWords=15;
constexpr uint64_t address(Piece p) { return 0x6123401000ull + 2*page*unsigned(p); }
static_assert(readOffset+(rows-1)*readPitch+width<page && writeOffset+(rows-1)*writePitch+width<page);
static_assert(address(ring)+page<vaLimit && address(source)>>21==address(ring)>>21);
static_assert(channel::bindOffset+4*(channel::bindWords+transferWords)<=page);

// Only channel, group and run queue zero. Three independent, page-aligned
// host IOVAs. No implicit downgrade of an incomplete request to VRAM.
struct SystemPages {
    uint64_t instance, userd, list;
    bool any() const { return instance || userd || list; }
    bool valid() const {
        constexpr auto target=channel::Target::coherent;
        return channel::pageWord(target,instance)!=UINT32_MAX &&
            channel::pageWord(target,userd)!=UINT32_MAX && channel::pageWord(target,list)!=UINT32_MAX &&
            instance!=userd && instance!=list && userd!=list;
    }
};
struct Plan {
    channel::Slots slots;
    uint64_t io[pages];
    uint32_t tag;
    SystemPages system{};
};
struct Data {
    uint8_t block[pages][page];
};
struct Image {
    Data host;
    uint8_t instance[page],userd[channel::userdBytes],runlist[16];
};
enum class State { invalid, initial, completed };

// Allocate off the kernel stack. Keep this CPU reference private, never
// mapped to the GPU. The separate observed copy must be synchronized and
// quiescent; even a valid result is not permission to retire a live queue.
class Trial final {
    Image image{};
    uint32_t tag=0;
public:
    Trial()=default;
    Trial(const Trial &)=delete;
    Trial &operator=(const Trial &)=delete;
    bool prepare(const Plan &);
    const Image *reference() const { return tag ? &image : nullptr; }
    State check(const Data &observed) const;
};
}
