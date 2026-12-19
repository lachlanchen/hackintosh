#pragma once
#include <IOKit/acpi/IOACPIPlatformDevice.h>
#include <kern/task.h>
#include <libkern/OSByteOrder.h>
#ifdef ORCHARD_PHYSICAL_GPIO
#if !defined(ORCHARD_MAPPED_VIDEO) || !defined(ORCHARD_IR_ID)
#error Physical GPIO review requires the mapped IR-capable camera build.
#endif
#include "GpioPage.hpp"
#endif
namespace {
struct Pads {
#ifdef ORCHARD_PHYSICAL_GPIO
    const char *failure="GPIO provider unavailable";
#endif
#ifdef ORCHARD_IR_ID
    IOMemoryMap *maps[3]{};
#else
    IOMemoryMap *maps[2]{};
#endif
    struct Pad { unsigned bank,offset,ownership,shift,lock,bit; };
    static constexpr Pad led{0,0x4b0,0x28,24,0xa4,22}, clk{1,0x520,0x34,16,0xac,12},
                         rst{1,0x4e8,0x30,20,0xac,5};
    ~Pads() { for (auto m:maps) if (m) m->release(); }
#ifdef ORCHARD_IR_ID
    bool map(bool infrared=false) {
        unsigned count=infrared ? 3 : 2;
#ifdef ORCHARD_PHYSICAL_GPIO
        failure="GPIO provider unavailable";
#endif
#else
    bool map() {
#endif
        OSDictionary *match=IOService::serviceMatching("VoodooGPIOSunrisePointLP");
        if (!match) return false;
        IOService *controller=IOService::copyMatchingService(match);
        match->release();
        if (!controller) return false;
        auto dev=OSDynamicCast(IOACPIPlatformDevice,controller->getProvider());
        auto name=dev ? OSDynamicCast(OSData,dev->getProperty("name")) : nullptr;
#ifdef ORCHARD_PHYSICAL_GPIO
        if (name && name->isEqualTo("INT344B",sizeof("INT344B")) && !controller->isInactive()) {
            for (unsigned i=0;i<count;++i) {
                failure=orchard::cio2::gpioPage(*dev,i,maps[i]);
                if (failure) break;
            }
            if (controller->getProvider()!=dev || controller->isInactive())
                failure="GPIO provider changed";
        }
        controller->release();
        return !failure;
#else
        if (name && name->isEqualTo("INT344B",sizeof("INT344B"))) {
#ifdef ORCHARD_IR_ID
            for (unsigned i=0;i<count;++i) {
                auto bar=dev->getDeviceMemoryWithIndex(i);
                // The third ACPI resource is COM3; COM2 is not a GPIO BAR.
                uint64_t expected=i==2 ? 0xfdac0000u : 0xfdaf0000u-i*65536;
                if (!bar || bar->getLength()!=65536 || bar->getPhysicalAddress()!=expected) break;
#else
            for (unsigned i=0;i<2;++i) {
                auto bar=dev->getDeviceMemoryWithIndex(i);
                if (!bar || bar->getLength()!=65536 || bar->getPhysicalAddress()!=0xfdaf0000u-i*65536) break;
#endif
                maps[i]=bar->createMappingInTask(kernel_task,0,kIOMapAnywhere|kIOMapInhibitCache|kIOMapUnique,0,4096);
                if (!maps[i] || maps[i]->getLength()!=4096) break;
            }
        }
        controller->release();
#ifdef ORCHARD_IR_ID
        if (infrared && (!maps[2] || maps[2]->getLength()!=4096)) return false;
#endif
        return maps[0] && maps[1] && maps[0]->getLength()==4096 && maps[1]->getLength()==4096;
#endif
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
