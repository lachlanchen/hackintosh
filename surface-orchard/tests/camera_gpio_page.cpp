#include <cassert>
#include <cstdint>
#include <cstdio>

using IOByteCount=uint64_t;
constexpr int kIOMemoryMapperNone=0x800, kIOMapAnywhere=1, kIOMapUnique=2;
constexpr int kIOMapReadOnly=4, kIOMapInhibitCache=8, kIOMapCacheMask=0x38;
constexpr int kernel_task=1;
#include "../camera/mapper/GpioPage.hpp"

struct Memory {
    uint64_t base;
    IOByteCount bytes,span;
    IOByteCount getLength() const { return bytes; }
    uint64_t getPhysicalSegment(IOByteCount off,IOByteCount *length,int opts) const {
        assert(!off && opts==kIOMemoryMapperNone);
        *length=span;
        return base;
    }
};
struct Page : Memory {
    int task=kernel_task, flags=kIOMapInhibitCache;
    uint64_t address=0x1000;
    int getAddressTask() const { return task; }
    int getMapOptions() const { return flags; }
    uint64_t getVirtualAddress() const { return address; }
};
struct Resource : Memory {
    Page *mapping;
    bool changed=false;
    Page *createMappingInTask(int task,uint64_t address,int options,int off,IOByteCount size) {
        assert(task==kernel_task && !address && !off && size==4096);
        assert(options==(kIOMapAnywhere|kIOMapUnique|kIOMapInhibitCache));
        if (changed) ++span;
        return mapping;
    }
};
struct Device {
    Resource *bar;
    unsigned index,reads=0;
    bool inactive=false,removed=false;
    bool isInactive() const { return inactive; }
    Resource *getDeviceMemoryWithIndex(unsigned n) {
        assert(n==index);
        return ++reads==2 && removed ? nullptr : bar;
    }
};
int main() {
    constexpr uint64_t base[]={0xfdaf0000,0xfdae0000,0xfdac0000};
    for (unsigned n=0;n<3;++n) for (int fault=0;fault<=18;++fault) {
        Page page{{base[n],4096,4096}};
        Resource bar{{base[n],65536,65536},&page};
        Device dev{&bar,n};
        Page *map=nullptr;
        unsigned index=n;
        switch (fault) {
        case 1: index=3; break;
        case 2: map=&page; break;
        case 3: dev.inactive=true; break;
        case 4: dev.bar=nullptr; break;
        case 5: ++bar.bytes; break;
        case 6: --bar.span; break;
        case 7: bar.base+=1ULL<<32; break;
        case 8: bar.mapping=nullptr; break;
        case 9: page.task=0; break;
        case 10: page.flags|=kIOMapReadOnly; break;
        case 11: page.flags=0; break;
        case 12: page.address=0; break;
        case 13: ++page.address; break;
        case 14: ++page.bytes; break;
        case 15: --page.span; break;
        case 16: page.base+=1ULL<<32; break;
        case 17: bar.changed=true; break;
        case 18: dev.removed=true; break;
        }
        const auto error=orchard::cio2::gpioPage(dev,index,map);
        assert(bool(error)==bool(fault));
        assert((map==&page)==(!fault || fault==2 || fault>=9));
    }
    puts("GPIO CPU page: three banks, 54 refusals. No register or pin access.");
}
