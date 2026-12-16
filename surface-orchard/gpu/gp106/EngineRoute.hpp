// SPDX-License-Identifier: MIT
#pragma once
#include "ChannelControl.hpp"
#include "EngineInventory.hpp"

namespace orchard::pascal::route {
constexpr unsigned entries=top::entries, queues=32, copies=top::copies;
struct Snapshot {
    uint64_t generation,ordinal;
    uint32_t boot,queueInfo,channels;
    uint32_t device[entries],runMask[queues];
};
struct Engine {
    uint32_t number,list,queueMask;
};
struct Routes {
    uint64_t generation,ordinal;
    uint32_t capacity,present,dedicated;
    Engine graphics,copy[copies];
};
struct Lane {
    uint32_t instance,engine,list,pbdma;
};

// Decode independent, complete reads. Membership is a physical PBDMA
// bitset, not the local RUNQ field in a Pascal channel entry.
bool decode(const Snapshot &,const Snapshot &,Routes &);
bool dedicatedLane(const Snapshot &,const Snapshot &,unsigned instance,unsigned capacity,Lane &);
bool dedicatedCopy(const Snapshot &,const Snapshot &,unsigned instance,
                   const channel::Slots &,Lane &);
}
