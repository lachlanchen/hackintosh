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
    constexpr bool operator==(Lane b) const {
        return instance==b.instance && engine==b.engine && list==b.list && pbdma==b.pbdma;
    }
};
// Separate namespaces: an IRQ number is not a reset or a fault ID.
struct Domains {
    uint32_t reset,interrupt,fault;
    constexpr bool valid() const {
        return reset && !(reset&(reset-1)) && interrupt && !(interrupt&(interrupt-1)) &&
               fault && !(fault&(fault-1));
    }
    constexpr bool operator==(Domains b) const {
        return reset==b.reset && interrupt==b.interrupt && fault==b.fault;
    }
};
struct Assignment {
    Lane lane;
    uint32_t channels;
    Domains domains;
    constexpr bool operator==(const Assignment &b) const {
        return lane==b.lane && channels==b.channels && domains==b.domains;
    }
};

// Decode independent, complete reads. Membership is a physical PBDMA
// bitset, not the local RUNQ field in a Pascal channel entry.
bool decode(const Snapshot &,const Snapshot &,Routes &);
bool dedicatedLane(const Snapshot &,const Snapshot &,unsigned instance,unsigned capacity,Lane &);
bool dedicatedAssignment(const Snapshot &,const Snapshot &,unsigned instance,Assignment &);
bool dedicatedCopy(const Snapshot &,const Snapshot &,unsigned instance,
                   const channel::Slots &,Lane &);
}
