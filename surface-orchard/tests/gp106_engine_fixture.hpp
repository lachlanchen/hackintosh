// SPDX-License-Identifier: MIT
#pragma once
#include "gp106_probe_fixture.hpp"
#include "../gpu/gp106/FrameProbe.hpp"
#ifdef ORCHARD_COLD_SERVICE
#include "../gpu/gp106/ColdService.hpp"
#endif
#include <initializer_list>

namespace orchard::pascal::frame {
struct EngineFixture {
    IOPCIDevice pci;
#ifdef ORCHARD_COLD_SERVICE
    OrchardGP106ColdService owner;
#else
    IOService owner;
#endif
    IOMapper mapper;
    uint64_t epoch,ready;
    Lease lease;
    Reading memory;
    Device device{pci,owner,mapper,{reinterpret_cast<uintptr_t>(IOMapper::gSystem)},epoch};
    gr::Routing result{};
    bool shared=false;

    explicit EngineFixture(Reading prior={{7,54,0x136000a1,0x307},{7,55,0x136000a1,0x307}})
        : epoch(prior.second.generation),ready(epoch),
          lease{epoch,prior.second.ordinal,0xe0000000,2},memory(prior) {
        pci.client=&owner;
        pci.parent=&mapper;
        owner.provider=&pci;
        auto &bar=pci.bar;
        bar.topology=true;
        bar.pages[0].words[0]=0x136000a1;
        bar.pages[1].words[0x604/4]=0x60002;
        for (unsigned i:{2u,4u}) {
            bar.pages[i].words[0x608/4]=5;
            auto m=bar.pages[i+1].words+0xc30/4;
            m[0]=3; m[1]=12; m[2]=16;
        }
    }
    void check(bool expected=false) {
        result.first.generation=99;
        result.second.ordinal=13;
        result.image.count=187;
        TopologyProbe probe;
        assert(probe.take(device,lease,shared?epoch:ready,memory,result)==expected);
        const unsigned checks=pci.checks;
        assert(!probe.take(device,lease,ready,memory,result) && pci.checks==checks);
        assert(!mapper.refs && !IOMapper::gSystem->refs);
        for (const auto &page:pci.bar.pages) {
            assert(page.acquired==page.unmapped && page.acquired==page.released);
        }
        if (!expected) {
            assert(result.first.generation==99 && result.second.ordinal==13 && result.image.count==187);
            return;
        }
        assert(pci.bar.calls==6 && result.first.ordinal==lease.previous+1 && result.second.ordinal==lease.previous+2);
        assert(result.first.count==9 && result.second.count==9 && result.image.generation==epoch);
        assert(result.image.topology.gpcs==2 && result.image.ordinal==result.second.ordinal);
        assert(gr::consistent(result.first,result.second,result.image));
        constexpr uint32_t keys[]={0x409604,0x502608,0x500c30,0x500c34,0x500c38,
                                   0x50a608,0x508c30,0x508c34,0x508c38};
        for (unsigned i=0;i<9;++i) assert(result.first.fields[i].key==keys[i]);
    }
};
#ifdef ORCHARD_ROUTE_PROBE
struct RouteFixture : EngineFixture {
    explicit RouteFixture(uint64_t generation=7)
        :EngineFixture({{generation,54,0x136000a1,0x307},{generation,55,0x136000a1,0x307}}) {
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
};
#endif
}
