// SPDX-License-Identifier: MIT
#include "EngineRoute.hpp"

namespace orchard::pascal::route {
namespace {
constexpr uint32_t chain=1u<<31, data=1, enumeration=2, type=3;
struct Device {
    unsigned fields,kind,instance,engine,list;
    bool routed;
};
struct State {
    unsigned engines,lists,shared;
    bool graphics;
    Routes routes;
};

bool append(State &s,const Device &d) {
    if (!(d.fields&(1u<<enumeration))) return false;
    if (!d.routed) return !(d.fields&(1u<<type)) || (d.kind>3 && d.kind!=0x13);
    // Never disregard an unknown owner when deciding whether a list is shared.
    if (!(d.fields&(1u<<type)) || d.engine==15 || (s.engines&(1u<<d.engine))) return false;
    s.engines|=1u<<d.engine;
    s.shared|=s.lists&(1u<<d.list);
    s.lists|=1u<<d.list;
    const Engine record{d.engine,d.list,0};
    if (!d.kind) {
        if (s.graphics || d.instance) return false;
        s.graphics=true;
        s.routes.graphics=record;
    } else if (d.kind<=3 || d.kind==0x13) {
        if (d.kind==0x13 ? !(d.fields&(1u<<data)) : d.instance!=0) return false;
        const unsigned index=d.kind==0x13 ? d.instance : d.kind-1;
        if (index>=copies || (s.routes.present&(1u<<index))) return false;
        s.routes.present|=1u<<index;
        s.routes.copy[index]=record;
    }
    return true;
}

bool parse(const Snapshot &a,State &s) {
    Device current{};
    for (auto word:a.device) {
        const unsigned field=word&3;
        if (!field) {
            if (word || current.fields) return false;
            continue;
        }
        if (word==UINT32_MAX || (current.fields&(1u<<field))) return false;
        current.fields|=1u<<field;
        switch (field) {
        case data:
            if (word&(1u<<30)) return false;
            current.instance=(word>>26)&15;
            break;
        case enumeration:
            if (!!(word&32)!=!!(word&16)) return false;
            current.routed=(word&32)!=0;
            current.engine=(word>>26)&15;
            current.list=(word>>21)&15;
            if (!current.routed && (current.engine || current.list)) return false;
            break;
        case type:
            current.kind=(word&~chain)>>2;
            break;
        }
        if (word&chain) continue;
        if (!append(s,current)) return false;
        current={};
    }
    return !current.fields && s.graphics && s.routes.present;
}
}

bool decode(const Snapshot &a,const Snapshot &b,Routes &out) {
    if (&a==&b || !a.generation || a.generation!=b.generation || !a.ordinal ||
        !b.ordinal || b.ordinal!=a.ordinal+1 || a.boot!=0x136000a1 || b.boot!=a.boot ||
        a.queueInfo==UINT32_MAX || a.queueInfo!=b.queueInfo ||
        !a.channels || a.channels>4096 || a.channels!=b.channels ||
        (a.channels&(a.channels-1)) ||
        __builtin_memcmp(a.device,b.device,sizeof(a.device)) ||
        __builtin_memcmp(a.runMask,b.runMask,sizeof(a.runMask))) return false;
    const unsigned count=a.queueInfo&255;
    State s{};
    if (!count || count>queues || !parse(a,s)) return false;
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
    auto &r=s.routes;
    r.generation=b.generation;
    r.ordinal=b.ordinal;
    r.capacity=b.channels;
    r.graphics.queueMask=members[r.graphics.list];
    for (unsigned i=0;i<copies;++i) if (r.present&(1u<<i)) {
        auto &ce=r.copy[i];
        ce.queueMask=members[ce.list];
        const unsigned bit=1u<<ce.list;
        if (!(s.shared&bit) && !(ce.queueMask&(ce.queueMask-1)) &&
            a.runMask[__builtin_ctz(ce.queueMask)]==bit) r.dedicated|=1u<<i;
    }
    out=r;
    return true;
}

bool dedicatedCopy(const Snapshot &a,const Snapshot &b,unsigned index,const channel::Slots &slots,Lane &out) {
    Routes r{};
    if (index>=copies || !channel::validSlots(slots) || slots.runQueue ||
        !decode(a,b,r) || slots.capacity!=r.capacity || !(r.dedicated&(1u<<index))) return false;
    const auto &ce=r.copy[index];
    out={index,ce.number,ce.list,unsigned(__builtin_ctz(ce.queueMask))};
    return true;
}
}
