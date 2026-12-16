// SPDX-License-Identifier: MIT
#pragma once
#include "EngineRoute.hpp"

namespace orchard::pascal::frame::acr {
constexpr uint32_t sec2Page=0x87000,pmuPage=0x10a000,regionSelector=0x100cd4;
constexpr uint32_t pmuReset=1u<<13,pmuInterrupt=1u<<24;

struct Controllers {
    uint64_t generation, ordinal;
    route::Domains sec2;
};

// No BAR access here. Nouveau resolves instance zero via TOP. On GP106
// require its page to agree with PSEC independently, and retain all three
// domain masks rather than deriving any of them from an engine number.
inline bool controllers(const route::Snapshot &a,const route::Snapshot &b,Controllers &out) {
    route::Routes routes{};
    if (!route::decode(a,b,routes)) return false;
    struct Record {
        route::Domains masks;
        uint32_t address,instance;
        bool secure;
    } current{};
    route::Domains chosen{},other{pmuReset,pmuInterrupt,0};
    bool found=false;
    for (uint32_t word:a.device) {
        switch (word&3) {
        case top::detail::data:
            current.address=word&0xfff000;
            current.instance=(word>>26)&15;
            if (word&4) {
                // Reject a seven-bit fault identity that GP106 would truncate.
                uint32_t fault=(word>>3)&127;
                if (fault>=32) return false;
                current.masks.fault=1u<<fault;
            }
            break;
        case top::detail::enumeration:
            if (word&4) current.masks.reset=1u<<((word>>9)&31);
            if (word&8) current.masks.interrupt=1u<<((word>>15)&31);
            break;
        case top::detail::type:
            current.secure=((word&~top::detail::chain)>>2)==0xd;
            break;
        }
        if (word&top::detail::chain) continue;
        if (current.secure) {
            if (found || current.instance || current.address!=sec2Page ||
                !current.masks.valid()) return false;
            chosen=current.masks;
            found=true;
        } else {
            // Include devices with no FIFO route, even if their type is unknown.
            if (current.address==sec2Page || current.address==pmuPage) return false;
            other.reset|=current.masks.reset;
            other.interrupt|=current.masks.interrupt;
            other.fault|=current.masks.fault;
        }
        current={};
    }
    if (!found || (chosen.reset&other.reset) || (chosen.interrupt&other.interrupt) ||
        (chosen.fault&other.fault)) return false;
    out={routes.generation,routes.ordinal,chosen};
    return true;
}
}
