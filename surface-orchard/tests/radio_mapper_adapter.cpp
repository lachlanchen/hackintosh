// SPDX-License-Identifier: MIT
#include "radio_mapper_fixture.hpp"
#include "../radio/mapper/RadioMapper.hpp"
#include <cstdio>

using orchard::radio::qualify;
using orchard::radio::Result;
using simulated::io;

namespace {
struct Hardware {
    IOService client;
    IOMapper system,mapper;
    IOPCIDevice pci;
    Hardware() {
        IOMapper::gSystem=&system;
        pci.number=2;
        mapper.number=3;
        pci.client=&client;
        pci.parent=&mapper;
        client.provider=&pci;
        io={&mapper};
    }
    ~Hardware() {
        IOMapper::gSystem=nullptr;
        assert(!io.allocations && !io.mappings && !io.prepared);
        assert(io.completions==io.clears && io.clears<=1);
    }
    void test(Result expected) {
        assert(qualify(pci,client,pci.epoch)==expected);
        assert(!mapper.refs && !system.refs);
        if (expected==Result::passed)
            assert(io.completions==1 && io.syncs==10 && io.ranges==11);
    }
};
}

int main() {
    unsigned observations;
    {
        Hardware h;
        h.test(Result::passed);
        observations=h.pci.copies;
        assert(observations==24);
    }
    for (unsigned f=0;f<26;++f) {
        Hardware h;
        switch (f) {
        case 0: h.pci.bus=2; break;
        case 1: h.pci.slot=1; break;
        case 2: h.pci.fn=1; break;
        case 3: h.pci.vendor^=1; break;
        case 4: h.pci.subsystem^=1; break;
        case 5: ++h.pci.revision; break;
        case 6: h.pci.pm=false; break;
        case 7: h.pci.capability=0; break;
        case 8: h.pci.capability=0x41; break;
        case 9: h.pci.capability=0xfc; break;
        case 10: h.pci.power=3; break;
        case 11: h.pci.command=6; break;
        case 12: h.pci.client=nullptr; break;
        case 13: h.client.provider=nullptr; break;
        case 14: h.client.active=false; break;
        case 15: h.client.requested=false; break;
        case 16: h.pci.active=false; break;
        case 17: h.pci.parent=&h.client; break;
        case 18: h.pci.parent=&h.system; break;
        case 19: h.mapper.active=false; break;
        case 20: h.mapper.dedicated=false; break;
        case 21: h.mapper.page=16384; break;
        case 22: h.pci.epoch=0; break;
        case 23: h.mapper.number=h.pci.number; break;
        case 24: IOMapper::gSystem=nullptr; break;
        case 25: IOMapper::gSystem=reinterpret_cast<IOMapper *>(1); break;
        }
        h.test(Result::refused);
        assert(!io.ranges && !io.syncs);
    }
    for (unsigned i=1;i<=observations;++i) {
        for (unsigned loss=0;loss<2;++loss) {
            Hardware h;
            (loss ? h.pci.lose : h.pci.change)=i;
            h.test(i<=2 ? Result::refused : Result::changed);
        }
    }
    for (unsigned n=1;n<=15;++n) {
        Hardware h;
        io.fault=n;
        h.test(n<=3 ? Result::allocation : n<=5 ? Result::preparation :
               n<=11 ? Result::address : n==12 ? Result::changed :
               n==13 ? Result::synchronization : Result::release);
        assert(io.completions==(n>5));
    }
    std::puts("8897 IOKit stand-in: explicit mapper, 26 owner refusals, 48 binding faults, 15 DMA faults. No hardware.");
}
