// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

namespace orchard::pascal::pmu {
// Conventional configuration space only. This is a narrow GP106 profile,
// not a general capability walker. Never follow a device-supplied pointer
// outside a checked header or touch a message address, data word or table.
class Isolation final {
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

    template<class PCI> static bool quiet(PCI &p,bool edge) {
        // INTx disabled, memory decode on, I/O and bus mastering off.
        // Interrupt status may reflect the internal HALT during polling.
        if (p.configRead16(uint8_t(4))!=command) return false;
        const unsigned status=p.configRead16(uint8_t(6));
        return (status&0xf910)==0x10 && (!edge || !(status&8));
    }
public:
    static constexpr uint16_t command=0x402;

    // Require stable, disabled delivery on both sides of the transaction.
    // The exclusive PCI owner must serialize all configuration changes.
    template<class PCI> bool matches(PCI &p,bool edge) const {
        if (!count || count>4 || !quiet(p,edge) || p.configRead8(uint8_t(0xe))!=header ||
            p.configRead8(uint8_t(0x34))!=list[0].position) return false;
        for (unsigned i=0;i<count;++i) {
            const auto &c=list[i];
            const unsigned next=i+1<count ? list[i+1].position : 0;
            if (p.configRead16(c.position)!=(c.id|(next<<8)) ||
                p.configRead16(uint8_t(c.position+2))!=c.control) return false;
        }
        return quiet(p,edge);
    }

    template<class PCI> bool capture(PCI &p) {
        if (count || !quiet(p,true)) return false;
        Isolation sample;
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
