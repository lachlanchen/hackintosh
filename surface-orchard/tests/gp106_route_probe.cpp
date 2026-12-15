// SPDX-License-Identifier: MIT
#include "gp106_engine_fixture.hpp"
#include <cstdio>

using namespace orchard::pascal;
using namespace orchard::pascal::frame;
namespace {
struct Fixture : EngineFixture {
    Fixture() {
        auto &bar=pci.bar;
        bar.topology=false;
        bar.routing=true;
        for (auto &p:bar.pages) std::memset(p.words,0,sizeof(p.words));
        auto id=bar.pages[0].words;
        id[0]=0x136000a1;
        id[0x200/4]=0x1100;
        auto top=bar.pages[1].words+0x700/4;
        top[0]=0x80000032; top[1]=0x80104001; top[2]=3;
        top[3]=0x84600032; top[4]=0x88104001; top[5]=0x4f;
        auto fifo=bar.pages[2].words;
        fifo[1]=0x500004; fifo[2]=4096;
        fifo[0x390/4+1]=1; fifo[0x390/4+3]=8;
    }
    void check(bool expected=false) {
        RouteEvidence value{};
        value.first.generation=20;
        value.second.ordinal=10;
        value.routes.present=77;
        RouteProbe probe;
        assert(probe.take(device,lease,shared?epoch:ready,memory,value)==expected);
        auto calls=pci.bar.calls,checks=pci.checks;
        assert(!probe.take(device,lease,ready,memory,value) && pci.bar.calls==calls && pci.checks==checks);
        assert(!mapper.refs && !IOMapper::gSystem->refs);
        for (const auto &p:pci.bar.pages) assert(p.acquired==p.unmapped && p.acquired==p.released);
        if (!expected) {
            assert(value.first.generation==20 && value.second.ordinal==10 && value.routes.present==77);
            return;
        }
        assert(calls==3 && value.first.generation==epoch && value.first.ordinal==lease.previous+1);
        assert(value.second.ordinal==lease.previous+2 && value.routes.ordinal==value.second.ordinal);
        assert(value.routes.present==4 && value.routes.dedicated==4);
        route::Lane lane{};
        assert(route::dedicatedCopy(value.first,value.second,2,{6144ull<<20,0x300000,0x800000,4096,12,15,0},lane));
        assert(lane.instance==2 && lane.engine==1 && lane.list==3 && lane.pbdma==3);
    }
};
}

int main() {
    IOMapper system;
    IOMapper::gSystem=&system;
    Fixture good;
    good.check(true);
    const auto n=good.pci.checks;
    for (unsigned i=1;i<=n;++i) {
        for (unsigned j=0;j<3;++j) {
            Fixture f;
            if (!j) f.pci.loseAt=i;
            else {
                f.pci.changeAt=i;
                f.pci.changeEpoch=j==1 ? &f.epoch : &f.ready;
            }
            f.check();
            assert(f.pci.checks==i);
        }
    }
    for (unsigned i=0;i<3;++i) for (unsigned j=0;j<11;++j) {
        Fixture f;
        auto &bar=f.pci.bar;
        auto &page=bar.pages[i];
        switch (j) {
        case 0: bar.fail=i+1; break;
        case 1: ++page.task; break;
        case 2: page.options^=kIOMapReadOnly; break;
        case 3: page.options^=kIOMapInhibitCache; break;
        case 4: page.fail=true; break;
        case 5: page.alias=i ? bar.pages[i-1].getVirtualAddress() : page.getVirtualAddress()+4; break;
        case 6: --page.extent; break;
        case 7: ++page.extent; break;
        case 8: page.shift=4096; break;
        case 9: page.shift=uint64_t(1)<<32; break;
        case 10: --page.bytes; break;
        }
        f.check();
        assert(bar.calls==(j==4 ? 3 : i+1));
    }
    for (unsigned i=0;i<72;++i) {
        Fixture f;
        auto &p=f.pci.bar.pages;
        if (i<2) f.pci.changeWord=p[0].words+(i?0x200/4:0);
        else if (i<66) f.pci.changeWord=p[1].words+0x700/4+i-2;
        else if (i<68) f.pci.changeWord=p[2].words+1+i-66;
        else f.pci.changeWord=p[2].words+0x390/4+i-68;
        f.pci.changeAt=(n-6)/2+5; // drained first sample, before second
        f.check();
        assert(f.pci.checks>=f.pci.changeAt);
    }
    for (unsigned i=0;i<14;++i) {
        Fixture f;
        auto &p=f.pci.bar.pages;
        switch (i) {
        case 0: f.shared=true; break;
        case 1: ++f.ready; break;
        case 2: ++f.epoch; break;
        case 3: --f.lease.previous; break;
        case 4: f.lease.command=f.pci.command=6; break;
        case 5: f.memory.first.sizeWord^=1; break;
        case 6: f.pci.power=3; break;
        case 7: p[0].words[0x200/4]=0x1000; break;
        case 8: p[0].words[0x200/4]=UINT32_MAX; break;
        case 9: p[0].words[0]=0; break;
        case 10: p[2].words[1]=0; break;
        case 11: p[2].words[1]=33; break;
        case 12: p[2].words[2]=4097; break;
        case 13: p[2].words[2]=0; break;
        }
        f.check();
        assert(f.pci.bar.calls==(i<7 ? 0u : i<10 ? 1u : 3u));
    }
    std::printf("GP106 routing probe: %u state losses, 33 map faults, 72 changed words. Simulated.\n",3*n);
}
