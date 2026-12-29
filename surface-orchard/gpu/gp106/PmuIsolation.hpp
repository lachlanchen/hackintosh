// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

namespace orchard::pascal::pmu {
// Conventional configuration space only. This is a narrow GP106 profile,
// not a general capability walker. Never follow a device-supplied pointer
// outside a checked header or touch a message address, data word or table.
class Isolation final {
public:
    static constexpr uint16_t command=0x402;
private:
#ifdef ORCHARD_PMU_DECODE
    template<class> friend class Decode;
    uint16_t expected=command;
#else
    static constexpr uint16_t expected=command;
#endif
    struct Capability {
        uint8_t position,id;
        uint16_t control;
    };
    Capability list[4]{};
    uint8_t count=0,header=0;
    static constexpr unsigned minimum=0x40;

    static unsigned extent(unsigned id,unsigned control) {
        if (control==0xffff) return 0;
        switch (id) {
        case 1: return (control&7)==3 ? 8 : 0; // PM 1.2
        case 5: {
            // No MSI enable, unknown control bits or invalid vector counts.
            const auto capable=(control>>1)&7;
            if (control&0xfe01 || capable>5 || ((control>>4)&7)>capable) return 0;
            return (control&0x80 ? 16 : 12)+(control&0x100 ? 8 : 0);
        }
        case 0x10: return (control&0xff)==2 ? 0x34 : 0; // v2 endpoint, rounded up
        case 0x11: return (control&0xb800) ? 0 : 12; // optional disabled MSI-X
        default: return 0;
        }
    }

#ifdef ORCHARD_PMU_DECODE
    template<class PCI> bool quiet(PCI &p,bool edge) const {
#else
    // The original polling object has a static, fixed-command predicate.
    template<class PCI> static bool quiet(PCI &p,bool edge) {
#endif
        // Polling always requires 0x402. Only the cold copy consumer
        // can compare a snapshot against a bus-mastering command.
        // Interrupt status may reflect the internal HALT during polling.
#ifdef ORCHARD_NESTED_POLL
        const uint32_t pair=p.configRead32(uint8_t(4));
        if (uint16_t(pair)!=expected) return false;
        const unsigned status=pair>>16;
#else
        if (p.configRead16(uint8_t(4))!=expected) return false;
        const unsigned status=p.configRead16(uint8_t(6));
#endif
        return (status&0xf910)==0x10 && (!edge || !(status&8));
    }
public:
#ifdef ORCHARD_NESTED_POLL
    // The initial walk bounded every header and rejected duplicate IDs.
    // Pin only a location and the expected header, never a power state.
    bool powerHeader(uint8_t position,uint32_t &word) const {
        if (!count || count>4) return false;
        for (unsigned i=0;i<count;++i) {
            const auto &c=list[i];
            if (c.id!=1 || c.position!=position) continue;
            const unsigned next=i+1<count ? list[i+1].position : 0;
            word=c.id|(next<<8)|(uint32_t(c.control)<<16);
            return true;
        }
        return false;
    }
#endif
#ifdef ORCHARD_COLD_COPY
    template<class PCI> bool copyState(PCI &p,uint16_t word) const {
        if (expected || (word!=0 && word!=2 && word!=6)) return false;
        auto snapshot=*this;
        snapshot.expected=word;
        return snapshot.matches(p,true);
    }
#endif
    // Require stable, disabled delivery on both sides of the transaction.
    // The exclusive PCI owner must serialize all configuration changes.
    template<class PCI> bool matches(PCI &p,bool edge) const {
        if (!count || count>4 || !quiet(p,edge) || p.configRead8(uint8_t(0xe))!=header ||
            p.configRead8(uint8_t(0x34))!=list[0].position) return false;
        for (unsigned i=0;i<count;++i) {
            const auto &c=list[i];
            const unsigned next=i+1<count ? list[i+1].position : 0;
#ifdef ORCHARD_NESTED_POLL
            if (p.configRead32(c.position)!=(c.id|(next<<8)|(uint32_t(c.control)<<16))) return false;
#else
            if (p.configRead16(c.position)!=(c.id|(next<<8)) ||
                p.configRead16(uint8_t(c.position+2))!=c.control) return false;
#endif
#if defined(ORCHARD_PMU_DECODE) || defined(ORCHARD_NESTED_POLL)
            // Require D0 without PME status and no PCIe device errors
            // or pending transactions even when decode is still off.
            if ((c.id==1 && (p.configRead16(uint8_t(c.position+4))&0x8003)) ||
                (c.id==16 && (p.configRead16(uint8_t(c.position+10))&0x2f))) return false;
#endif
        }
        return quiet(p,edge);
    }

    template<class PCI> bool capture(PCI &p) {
        if (count || !quiet(p,true)) return false;
        Isolation sample;
#ifdef ORCHARD_PMU_DECODE
        sample.expected=expected;
#endif
        sample.header=p.configRead8(uint8_t(0xe));
        if (sample.header&0x7f) return false;
        unsigned position=p.configRead8(uint8_t(0x34)),low=minimum,seen=0;
        while (position) {
            if (sample.count>=4 || position<low || position>0xfc || (position&3)) return false;
            const unsigned word=p.configRead16(uint8_t(position)),id=word&255;
            const uint16_t control=p.configRead16(uint8_t(position+2));
            const auto length=extent(id,control);
            if (!length || length>256-position || id>=32 || (seen&(1u<<id))) return false;
            sample.list[sample.count++]={uint8_t(position),uint8_t(id),control};
            seen|=1u<<id;
            low=position+length;
            position=word>>8;
        }
        constexpr unsigned required=(1u<<1)|(1u<<5)|(1u<<16);
        if ((seen&required)!=required || !sample.matches(p,true)) return false;
        *this=sample;
        return true;
    }
};
}
