#pragma once
#include <IOKit/acpi/IOACPIPlatformDevice.h>
#include <kern/task.h>
#include <libkern/OSByteOrder.h>
namespace {
struct Pads {
    IOMemoryMap *maps[2]{};
    struct Pad { unsigned bank,offset,ownership,shift,lock,bit; };
    static constexpr Pad led{0,0x4b0,0x28,24,0xa4,22}, clk{1,0x520,0x34,16,0xac,12},
                         rst{1,0x4e8,0x30,20,0xac,5};
    ~Pads() { for (auto m:maps) if (m) m->release(); }
    bool map() {
        OSDictionary *match=IOService::serviceMatching("VoodooGPIOSunrisePointLP");
        if (!match) return false;
        IOService *controller=IOService::copyMatchingService(match);
        match->release();
        if (!controller) return false;
        auto dev=OSDynamicCast(IOACPIPlatformDevice,controller->getProvider());
        auto name=dev ? OSDynamicCast(OSData,dev->getProperty("name")) : nullptr;
        if (name && name->isEqualTo("INT344B",sizeof("INT344B"))) {
            for (unsigned i=0;i<2;++i) {
                auto bar=dev->getDeviceMemoryWithIndex(i);
                if (!bar || bar->getLength()!=65536 || bar->getPhysicalAddress()!=0xfdaf0000u-i*65536) break;
                maps[i]=bar->createMappingInTask(kernel_task,0,kIOMapAnywhere|kIOMapInhibitCache|kIOMapUnique,0,4096);
                if (!maps[i] || maps[i]->getLength()!=4096) break;
            }
        }
        controller->release();
        return maps[0] && maps[1] && maps[0]->getLength()==4096 && maps[1]->getLength()==4096;
    }
    volatile void *base(Pad p) const { return reinterpret_cast<volatile void *>(maps[p.bank]->getVirtualAddress()); }
    bool output(Pad p, uint32_t &word) const {
        word=OSReadLittleInt32(base(p),p.offset);
        return (OSReadLittleInt32(base(p),0x0c)&0xffff)==0x400 &&
            word!=UINT32_MAX && !(word & ((7u<<10)|(1u<<8))) &&
            !((OSReadLittleInt32(base(p),p.ownership)>>p.shift)&15) &&
            !(OSReadLittleInt32(base(p),p.lock)&(1u<<p.bit));
    }
    bool put(Pad p, bool high) const {
        uint32_t w=0;
        if (!output(p,w)) return false;
        OSWriteLittleInt32(base(p),p.offset,(w&~1u)|high);
        return output(p,w) && bool(w&1)==high;
    }
    bool idle(Pad p) const { uint32_t w=0; return output(p,w) && !(w&1); }
};
}
