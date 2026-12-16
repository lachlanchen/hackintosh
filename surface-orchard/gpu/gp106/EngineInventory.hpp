// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

namespace orchard::pascal::top {
constexpr unsigned entries=64,copies=4;
// TOP lists engine affiliations, not queue membership, power or access.
struct Engine { unsigned number,list; };
struct Inventory {
    unsigned engines,lists,shared,present;
    Engine graphics,copy[copies];
};
namespace detail {
constexpr uint32_t chain=1u<<31, data=1, enumeration=2, type=3;
struct Device {
    unsigned fields,kind,instance,engine,list;
    bool routed;
};
struct State : Inventory {
    bool hasGraphics;
};

inline bool append(State &s,const Device &d) {
    if (!(d.fields&(1u<<enumeration))) return false;
    if (!d.routed) return !(d.fields&(1u<<type)) || (d.kind>3 && d.kind!=0x13);
    // Never disregard an unknown owner when deciding whether a list is shared.
    if (!(d.fields&(1u<<type)) || d.engine==15 || (s.engines&(1u<<d.engine))) return false;
    s.engines|=1u<<d.engine;
    s.shared|=s.lists&(1u<<d.list);
    s.lists|=1u<<d.list;
    const Engine record{d.engine,d.list};
    if (!d.kind) {
        if (s.hasGraphics || d.instance) return false;
        s.hasGraphics=true;
        s.graphics=record;
    } else if (d.kind<=3 || d.kind==0x13) {
        if (d.kind==0x13 ? !(d.fields&(1u<<data)) : d.instance!=0) return false;
        const unsigned index=d.kind==0x13 ? d.instance : d.kind-1;
        if (index>=copies || (s.present&(1u<<index))) return false;
        s.present|=1u<<index;
        s.copy[index]=record;
    }
    return true;
}
}

inline bool parse(const uint32_t (&words)[entries],Inventory &out) {
    using namespace detail;
    State s{};
    Device current{};
    for (auto word:words) {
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
    if (current.fields || !s.hasGraphics || !s.present) return false;
    out=s;
    return true;
}

// Only for a routed engine in an already validated table. The reset ID,
// when present, indexes MC_ENABLE. Neither the engine nor the instance
// number is a substitute. Do not infer ownership of a reset domain.
inline uint32_t enableMask(const uint32_t (&words)[entries],unsigned engine) {
    if (engine>=15) return 0;
    uint32_t mask=0;
    for (const auto word:words) {
        if ((word&3)!=detail::enumeration || !(word&32) || ((word>>26)&15)!=engine) continue;
        if (mask || !(word&16) || !(word&4)) return 0;
        mask=1u<<((word>>9)&31);
    }
    return mask;
}
}
