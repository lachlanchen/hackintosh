// SPDX-License-Identifier: MIT
#include "gp106_engine_fixture.hpp"
#include <cstdio>

using namespace orchard::pascal::frame;

static void engine() {
    EngineFixture good;
    good.check(true);
    const unsigned n=good.pci.checks;
    for (unsigned i=1;i<=n;++i) {
        EngineFixture mapper;
        mapper.pci.loseAt=i;
        mapper.check();
        assert(mapper.pci.checks==i);
        for (unsigned j=0;j<2;++j) {
            EngineFixture generation;
            generation.pci.changeAt=i;
            generation.pci.changeEpoch=j?&generation.epoch:&generation.ready;
            generation.check();
            assert(generation.pci.checks==i);
        }
    }
    for (unsigned i=0;i<6;++i) {
        for (unsigned j=0;j<11;++j) {
            EngineFixture f;
            auto &bar=f.pci.bar;
            auto &page=bar.pages[i];
            switch (j) {
            case 0: bar.fail=i+1; break;
            case 1: ++page.task; break;
            case 2: page.options^=kIOMapReadOnly; break;
            case 3: page.options^=kIOMapInhibitCache; break;
            case 4: page.fail=true; break;
            case 5: page.alias=i?bar.pages[i-1].getVirtualAddress():page.getVirtualAddress()+4; break;
            case 6: --page.extent; break;
            case 7: ++page.extent; break;
            case 8: page.shift=4096; break;
            case 9: page.shift=uint64_t(1)<<32; break;
            case 10: --page.bytes; break;
            }
            f.check();
            assert(bar.calls==(j==4 ? 6 : i+1));
        }
    }
    for (unsigned i=0;i<10;++i) {
        EngineFixture f;
        switch (i) {
        case 0: f.shared=true; break;
        case 1: ++f.ready; break;
        case 2: ++f.epoch; break;
        case 3: ++f.lease.previous; break;
        case 4: f.memory.second.sizeWord^=1; break;
        case 5: --f.memory.first.ordinal; break;
        case 6: ++f.memory.first.generation; ++f.memory.second.generation; break;
        case 7: f.lease.command=f.pci.command=6; break;
        case 8: f.lease.previous=~uint64_t(0)-1; break;
        case 9: f.pci.power=3; break;
        }
        f.check();
        assert(!f.pci.bar.calls);
    }
    for (unsigned i=0;i<10;++i) {
        EngineFixture f;
        auto &pages=f.pci.bar.pages;
        if (!i) f.pci.changeWord=&pages[0].words[0];
        else if (i==1) f.pci.changeWord=&pages[1].words[0x604/4];
        else {
            const unsigned cluster=i>=6?4:2, field=(i-2)%4;
            f.pci.changeWord=field ? &pages[cluster+1].words[0xc30/4+field-1]
                                   : &pages[cluster].words[0x608/4];
        }
        f.pci.changeAt=n/2;
        f.check();
        assert(f.pci.checks>=f.pci.changeAt);
    }
    for (unsigned i=0;i<32;++i) {
        EngineFixture f;
        f.pci.bar.pages[1].words[0x604/4]=i;
        f.check(i==2);
        assert(f.pci.bar.calls==(i==2 ? 6 : 2));
    }
    EngineFixture overlap;
    overlap.pci.bar.pages[3].words[0xc30/4]=7;
    overlap.check();
    std::printf("GP106 topology: 6 read-only pages, %u state losses, 66 map faults, 32 cluster counts, no hardware.\n",3*n);
}


int main() {
    IOMapper system;
    IOMapper::gSystem=&system;
    engine();
    for (unsigned fault=0;fault<43;++fault) {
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
        case 34: --bar.extent; break;
        case 35: ++bar.extent; break;
        case 36: bar.shift=uint64_t(1)<<32; break;
        case 37: --a.extent; break;
        case 38: ++b.extent; break;
        case 39: a.shift=uint64_t(1)<<32; break;
        case 40: b.shift=uint64_t(1)<<32; break;
        case 41: ++a.bytes; break;
        case 42: --b.bytes; break;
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
        if (fault>=25 && fault<34) assert(pci.checks==pci.loseAt);
        if ((fault && fault<=15) || (fault>=34 && fault<=36)) assert(!bar.calls);
        if (fault>=37) assert(bar.calls==(fault%2 ? 1u : 2u));
        if (fault==24) assert(bar.calls==1 && a.released);
    }
    IOMapper::gSystem=nullptr;
    std::puts("GP106 adapter: simulated PCI owner, page teardown, 42 rejected cases; no IOKit.");
}
