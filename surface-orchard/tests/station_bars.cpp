// SPDX-License-Identifier: MIT
#include "../radio/fusion/StationBars.hpp"
#include <cassert>
#include <cstring>
#include <cstdio>

constexpr uint64_t size=1u<<20, base=0x7300000000ull;
struct Memory {
    uint64_t physical, length=size, contiguous=size;
    uint64_t getLength() { return length; }
    uint64_t getPhysicalSegment(unsigned offset,uint64_t *bytes,unsigned mode) {
        assert(offset==0 && mode==42);
        *bytes=contiguous;
        return physical;
    }
};
struct Map {
    Memory *memory;
    uint64_t address=1, bytes=size;
    auto getMemoryDescriptor() { return memory; }
    auto getVirtualAddress() { return address; }
    auto getLength() { return bytes; }
};
struct State {
    unsigned resourceStatus=0,resourceCount=0;
    struct Bar {
        bool present=false,isMemory=false,is64Bit=false,isContinuation=false;
        uint64_t configValue=0,length=0;
        uint32_t rawLow=0,rawHigh=0;
        Map *directMap=nullptr;
        volatile void *mappedPtr=nullptr;
        unsigned mappedResource=~0u;
        const char *mappingStatus=nullptr;
    } bars[6];
    struct Resource { uint64_t physicalAddress=0,length=0; bool claimed=false; } resources[2];
    State() {
        for (unsigned n=0;n<2;++n) {
            auto &b=bars[2*n];
            b.present=b.isMemory=b.is64Bit=bars[2*n+1].isContinuation=true;
            b.configValue=base+size*n+12;
            b.rawLow=uint32_t(b.configValue);
            b.rawHigh=b.configValue>>32;
        }
    }
};
struct Endpoint {
    Memory memories[2]={{base},{base+size}};
    Map maps[2]={{memories},{memories+1}};
    Memory *slots[2]={memories,memories+1};
    unsigned count=2,flip=1,fail=3;
    bool moved=false;
    unsigned getDeviceMemoryCount() { return count; }
    Memory *getDeviceMemoryWithRegister(unsigned reg) { return slots[(reg-16)/8]; }
    Memory *getDeviceMemoryWithIndex(unsigned i) { return memories+(i^flip); }
    Map *mapDeviceMemoryWithIndex(unsigned i) { return i==fail ? nullptr : maps+(i^flip); }
    uint32_t configRead32(unsigned reg) {
        const auto value=base+size*((reg-16)/8)+12;
        return uint32_t(value >> ((reg&4)?32:0)) ^ moved;
    }
};
int main() {
    for (unsigned flip=0;flip<2;++flip) {
        Endpoint pci;
        State state;
        pci.flip=flip;
        assert(orchard::fusion::stationBars(pci,state,42u));
        for (unsigned i=0;i<2;++i) {
            auto &bar=state.bars[2*i];
            assert(bar.mappedResource==(i^flip) && bar.directMap==pci.maps+i);
            assert(state.resources[i^flip].physicalAddress==base+i*size);
            assert(!std::strcmp(bar.mappingStatus,"indexed-resource"));
        }
    }
    auto reject=[](auto change) {
        Endpoint p;
        State s;
        change(p,s);
        assert(!orchard::fusion::stationBars(p,s,42u));
    };
    reject([](auto &p,auto &){p.memories[0].physical=0x110000000;});
    reject([](auto &p,auto &){p.memories[1].contiguous-=4096;});
    reject([](auto &p,auto &){p.memories[1].length+=4096;});
    reject([](auto &p,auto &){p.count=3;});
    reject([](auto &p,auto &){p.slots[0]=p.slots[1];});
    reject([](auto &p,auto &){p.slots[1]=nullptr;});
    reject([](auto &p,auto &){p.fail=0;});
    reject([](auto &p,auto &){p.moved=true;});
    reject([](auto &p,auto &){p.maps[1].memory=p.memories;});
    reject([](auto &p,auto &){p.maps[1].bytes--;});
    reject([](auto &p,auto &){p.maps[0].address=0;});
    reject([](auto &,auto &s){s.resourceStatus=1;});
    reject([](auto &,auto &s){s.bars[2].configValue=s.bars[0].configValue;});
    reject([](auto &,auto &s){s.bars[2].configValue^=8;});
    reject([](auto &,auto &s){s.bars[4].present=true;});
    puts("Station BARs: both index orders, 15 mapping refusals. Host only.");
}
