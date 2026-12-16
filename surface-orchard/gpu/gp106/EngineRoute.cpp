// SPDX-License-Identifier: MIT
#include "EngineRoute.hpp"

namespace orchard::pascal::route {

bool decode(const Snapshot &a,const Snapshot &b,Routes &out) {
    if (&a==&b || !a.generation || a.generation!=b.generation || !a.ordinal ||
        !b.ordinal || b.ordinal!=a.ordinal+1 || a.boot!=0x136000a1 || b.boot!=a.boot ||
        a.queueInfo==UINT32_MAX || a.queueInfo!=b.queueInfo ||
        !a.channels || a.channels>4096 || a.channels!=b.channels ||
        (a.channels&(a.channels-1)) ||
        __builtin_memcmp(a.device,b.device,sizeof(a.device)) ||
        __builtin_memcmp(a.runMask,b.runMask,sizeof(a.runMask))) return false;
    const unsigned count=a.queueInfo&255;
    top::Inventory s{};
    if (!count || count>queues || !top::parse(a.device,s)) return false;
    uint32_t members[16]={};
    for (unsigned i=0;i<queues;++i) {
        const auto mask=a.runMask[i];
        if (i>=count) {
            if (mask) return false;
            continue;
        }
        if (mask&~s.lists) return false;
        for (unsigned list=0;list<16;++list)
            if (mask&(1u<<list)) members[list]|=1u<<i;
    }
    for (unsigned i=0;i<16;++i)
        if ((s.lists&(1u<<i)) && (!members[i] || __builtin_popcount(members[i])>2)) return false;
    Routes r{b.generation,b.ordinal,b.channels,s.present,0,
             {s.graphics.number,s.graphics.list,members[s.graphics.list]}, {}};
    for (unsigned i=0;i<copies;++i) if (r.present&(1u<<i)) {
        auto &ce=r.copy[i];
        ce={s.copy[i].number,s.copy[i].list,members[s.copy[i].list]};
        const unsigned bit=1u<<ce.list;
        if (!(s.shared&bit) && !(ce.queueMask&(ce.queueMask-1)) &&
            a.runMask[__builtin_ctz(ce.queueMask)]==bit) r.dedicated|=1u<<i;
    }
    out=r;
    return true;
}

bool dedicatedLane(const Snapshot &a,const Snapshot &b,unsigned index,unsigned capacity,Lane &out) {
    Routes r{};
    if (index>=copies || !decode(a,b,r) || capacity!=r.capacity || !(r.dedicated&(1u<<index)))
        return false;
    const auto &ce=r.copy[index];
    out={index,ce.number,ce.list,unsigned(__builtin_ctz(ce.queueMask))};
    return true;
}

bool dedicatedCopy(const Snapshot &a,const Snapshot &b,unsigned index,const channel::Slots &slots,Lane &out) {
    return channel::validSlots(slots) && !slots.runQueue && dedicatedLane(a,b,index,slots.capacity,out);
}

// A private PBDMA need not have private interrupt, reset or fault paths.
// Include even TOP records with no PFIFO route in the conflict set. No
// permission to acknowledge interrupts or reset hardware follows from this.
bool dedicatedAssignment(const Snapshot &a,const Snapshot &b,unsigned index,Assignment &out) {
    Lane lane{};
    if (!dedicatedLane(a,b,index,a.channels,lane)) return false;
    Domains current{},chosen{},other{};
    bool selected=false;
    for (const auto word:a.device) {
        // decode() has already validated both complete TOP chains.
        if ((word&3)==top::detail::enumeration) {
            selected=(word&32) && ((word>>26)&15)==lane.engine;
            if (word&4) current.reset=1u<<((word>>9)&31);
            if (word&8) current.interrupt=1u<<((word>>15)&31);
        } else if ((word&3)==top::detail::data && (word&4)) {
            // The generic Nouveau decoder retains seven bits. GP106's
            // field is five bits. Never truncate an ambiguous identity.
            const unsigned id=(word>>3)&127;
            if (id>=32) return false;
            current.fault=1u<<id;
        }
        if (word&top::detail::chain) continue;
        if (selected) chosen=current;
        else {
            other.reset|=current.reset;
            other.interrupt|=current.interrupt;
            other.fault|=current.fault;
        }
        selected=false;
        current={};
    }
    if (!chosen.valid() || (other.reset&chosen.reset) || (other.interrupt&chosen.interrupt) ||
        (other.fault&chosen.fault)) return false;
    out={lane,a.channels,chosen};
    return true;
}
}
