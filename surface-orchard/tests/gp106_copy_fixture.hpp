// SPDX-License-Identifier: MIT
#pragma once
#include "gp106_dma_fixture.hpp"
#include "gp106_engine_fixture.hpp"
#include "../gpu/gp106/CopyMemory.hpp"

namespace orchard::pascal::copy {
struct Fixture : frame::RouteFixture {
    uint64_t ticket=43;
    Hold hold{mapper,epoch,ready,ticket};
    frame::Grant grant{epoch,ticket,{0x400000,0x202000},4096,12,15,0};
    frame::RouteEvidence evidence{};
    unsigned index=2;
    uint32_t tag=0x123abc;
    Memory dma;
    IOReturn cleanup=kIOReturnBusy;

    explicit Fixture(bool buffered=false,uint64_t generation=7) : frame::RouteFixture(generation) {
        fixture::bus={};
        fixture::bus.buffered=buffered;
        memory.enabled={0x2030112c,0xa};
        auto *table=pci.bar.pages[1].words+0x700/4;
        table[0]|=12|(12u<<9)|(12u<<15);
        table[1]|=4;
        table[3]|=12|(21u<<9)|(9u<<15);
        table[4]|=4|(25u<<3);
#ifdef ORCHARD_COLD_COPY
        // Initial hardware contents, not a pre-probe. The first real
        // route read in this fixture is made by the copy reservation.
        const auto *fifo=pci.bar.pages[2].words;
        auto &s=evidence.second;
        s.queueInfo=fifo[1];
        s.channels=fifo[2];
        __builtin_memcpy(s.device,table,sizeof(s.device));
        __builtin_memcpy(s.runMask,fifo+0x390/4,sizeof(s.runMask));
#else
        frame::RouteProbe probe;
        assert(probe.take(device,lease,ready,memory,evidence));
#endif
    }
    IOReturn prepare() { return dma.prepare(hold,memory,evidence,grant,index,tag,cleanup); }
    IOReturn prepareSystem() {
        return dma.prepareSystem(hold,memory,evidence,ticket,index,tag,cleanup);
    }
    void released(IOReturn result=kIOReturnSuccess) {
        const auto &b=fixture::bus;
        assert(dma.discard()==result && dma.discard()==result && !b.bytes && !b.shadow);
        assert(!b.allocations && !b.commands && b.releases==b.detaches && b.releases<=1);
        const auto &c=b.controls;
        assert(!c.bytes && !c.shadow && !c.commands && c.releases==c.detaches && c.releases<=1);
        assert(prepare()==kIOReturnBusy && cleanup==result);
        assert(prepareSystem()==kIOReturnBusy && cleanup==result);
    }
};
}
