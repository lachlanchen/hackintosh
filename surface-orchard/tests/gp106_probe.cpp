// SPDX-License-Identifier: MIT
#include "gp106_probe_fixture.hpp"
#include "../gpu/gp106/FrameProbe.hpp"
#include <cstdio>

using namespace orchard::pascal::frame;

int main() {
    IOMapper system;
    for (unsigned fault=0;fault<34;++fault) {
        IOPCIDevice pci;
        IOService owner;
        IOMapper mapper;
        IOMapper::gSystem=&system;
        pci.client=&owner;
        owner.provider=&pci;
        pci.parent=&mapper;
        auto &bar=pci.bar;
        auto &a=bar.pages[0],&b=bar.pages[1];
        a.words[0]=0x136000a1;
        b.words[0xce0/4]=0x307;
        uint64_t epoch=7;
        switch (fault) {
        case 0: break;
        case 1: owner.active=false; break;
        case 2: pci.active=false; break;
        case 3: pci.client=nullptr; break;
        case 4: owner.provider=nullptr; break;
        case 5: mapper.active=false; break;
        case 6: mapper.page=16384; break;
        case 7: mapper.dedicated=false; break;
        case 8: pci.parent=&system; break;
        case 9: IOMapper::gSystem=&mapper; break;
        case 10: ++pci.revision; break;
        case 11: pci.power=3; break;
        case 12: pci.command|=4; break;
        case 13: --bar.length; break;
        case 14: ++bar.base; break;
        case 15: ++epoch; break;
        case 16: bar.fail=1; break;
        case 17: bar.fail=2; break;
        case 18: ++a.task; break;
        case 19: ++b.task; break;
        case 20: a.options^=kIOMapReadOnly; break;
        case 21: b.options^=kIOMapInhibitCache; break;
        case 22: a.fail=true; break;
        case 23: b.fail=true; break;
        case 24: ++a.words[0]; break;
        default: pci.loseAt=fault-24;
        }
        const auto originalA=a.words[0],originalB=b.words[0xce0/4];
        Probe probe;
        Reading r{};
        Device device{pci,owner,mapper,{reinterpret_cast<uintptr_t>(&system)},epoch};
        Lease lease{7,53,0xe0000000,2};
        assert(measure(probe,device,lease,r)==!fault);
        const unsigned checks=pci.checks;
        assert(!measure(probe,device,lease,r) && pci.checks==checks);
        assert(!system.refs && !mapper.refs);
        assert(a.acquired==a.released && b.acquired==b.released);
        assert(originalA==a.words[0] && originalB==b.words[0xce0/4]);
        if (fault) assert(!r.first.generation && !r.second.generation);
        else assert(r.first.ordinal==54 && r.second.ordinal==55 && pci.checks==9);
        if (fault>=25) assert(pci.checks==pci.loseAt);
        if (fault && fault<=15) assert(!bar.calls);
        if (fault==24) assert(bar.calls==1 && a.released);
    }
    IOMapper::gSystem=nullptr;
    std::puts("GP106 adapter: simulated PCI owner, page teardown, 33 rejected cases; no IOKit.");
}
