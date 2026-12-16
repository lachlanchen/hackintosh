// SPDX-License-Identifier: MIT
#include "gp106_copy_fixture.hpp"
#include <cstdio>

using namespace orchard::pascal;
using namespace orchard::pascal::copy;
using fixture::bus;

static void placement() {
    Fixture f;
    Placement p{};
    f.evidence.routes={}; // The two device observations are authoritative.
    assert(place(f.memory,f.evidence,f.grant,f.index,p));
    assert(p.generation==7 && p.ticket==43 && p.ordinal==57 && p.slots.instanceVram==0x400000);
    assert(p.slots.userdPoolVram==0x401000 && p.runlist==0x601000);
    assert(p.lane.instance==2 && p.lane.list==3 && p.lane.pbdma==3 && p.lane.engine==1);
    // Valid generic TOP layouts can exceed the GP106 status arrays.
    for (unsigned engine=8;engine<15;++engine) {
        auto e=f.evidence;
        e.first.device[3]=e.second.device[3]=0x80600032u|(engine<<26);
        route::Lane lane{};
        assert(route::dedicatedCopy(e.first,e.second,f.index,p.slots,lane) && lane.engine==engine);
        Placement unused{};
        assert(place(f.memory,e,f.grant,f.index,unused)==(engine==8));
    }
    for (unsigned queue=4;queue<32;++queue) {
        Fixture invalid;
        for (auto *s:{&invalid.evidence.first,&invalid.evidence.second}) {
            s->queueInfo=(s->queueInfo&~255u)|(queue+1);
            s->runMask[queue]=s->runMask[3];
            s->runMask[3]=0;
        }
        const auto &e=invalid.evidence;
        route::Lane lane{};
        assert(route::dedicatedCopy(e.first,e.second,invalid.index,p.slots,lane) && lane.pbdma==queue);
        assert(invalid.prepare()==kIOReturnBadArgument && !bus.allocations && !bus.commands && !bus.releases);
        invalid.released();
    }
    for (int i=0;i<19;++i) {
        auto g=f.grant;
        auto m=f.memory;
        auto e=f.evidence;
        auto instance=f.index;
        switch (i) {
        case 0: --m.first.generation; break;
        case 1: --m.first.ordinal; --m.second.ordinal; break;
        case 2: g.ticket=0; break;
        case 3: --g.generation; break;
        case 4: g.extent.offset=0x30000; break;
        case 5: g.extent.offset=(6ull<<30)-0x300000; break;
        case 6: g.extent.bytes-=page; break;
        case 7: ++g.extent.offset; break;
        case 8: ++g.extent.bytes; break;
        case 9: g.extent.bytes=UINT64_MAX-4095; break;
        case 10: g.channel=g.channels; break;
        case 11: g.group=g.channels; break;
        case 12: g.runQueue=1; break;
        case 13: g.channels/=2; break;
        case 14: --instance; break;
        case 15: ++e.first.ordinal; break;
        case 16: e.first.runMask[3]=e.second.runMask[3]=9; break;
        case 17: e.first.device[3]^=1u<<21; break;
        case 18: e.first.generation=e.second.generation=8; break;
        }
        p.ticket=100;
        assert(!place(m,e,g,instance,p) && p.ticket==100);
    }
}

static void rejected() {
    for (int i=0;i<11;++i) {
        Fixture f;
        switch (i) {
        case 0: f.tag=0; break;
        case 1: f.tag=UINT32_MAX; break;
        case 2: bus.failBuffer=true; break;
        case 3: bus.failCommand=true; break;
        case 4: bus.failAttach=true; break;
        case 5: bus.failReference=true; break;
        case 6: bus.failPublish=true; break;
        case 7: bus.failRead=1; break;
        case 8: bus.first=0; break;
        case 9: ++bus.first; break;
        case 10: bus.first=(1ull<<vm::dmaBits)-2*page; break;
        }
        assert(f.prepare()!=kIOReturnSuccess && f.cleanup==kIOReturnSuccess);
        f.released();
    }
    for (int i=0;i<3;++i) {
        Fixture f;
        bus.failPublish=true;
        bus.failComplete=i!=0;
        bus.failDetach=i!=1;
        const auto expected=i ? kIOReturnNoResources : kIOReturnBusy;
        assert(f.prepare()==kIOReturnIOError && f.cleanup==expected);
        f.released(expected);
    }
}

static void pagesAndLeases(bool buffered) {
    for (unsigned i=0;i<pages;++i) for (int mode=0;mode<6;++mode) {
        if (!i && mode==1) continue;
        Fixture f(buffered);
        if (mode==0) bus.badSegment=i;
        if (mode==1) bus.duplicateSegment=i;
        if (mode==2) bus.shiftSegment=i;
        if (mode==3) { bus.changeRead=1; bus.changeOffset=i*page; }
        if (mode<4) {
            assert(f.prepare()!=kIOReturnSuccess && !f.cleanup);
        } else {
            assert(!f.prepare() && !f.cleanup);
            if (mode==4) bus.shiftSegment=i;
            else bus.deviceBytes()[i*page+page-1]^=1;
            assert(f.dma.verifyInitial(f.hold)==kIOReturnIOError);
            assert(f.dma.verifyInitial(f.hold)==kIOReturnNotReady);
        }
        f.released();
    }
    for (int i=0;i<7;++i) {
        Fixture f(buffered);
        assert(!f.prepare() && !f.cleanup);
        assert(bus.mapper==&f.mapper && bus.writes==1 && bus.reads==1 && bus.walks==2);
        assert(!f.dma.verifyInitial(f.hold) && bus.reads==2 && bus.walks==3);
        assert(OSReadLittleInt32(bus.deviceBytes(),fence*page+releaseOffset)==~f.tag);
        uint64_t another=f.ticket;
        IOMapper other;
        if (i==0) ++f.epoch;
        if (i==1) ++f.ready;
        if (i==2) ++f.ticket;
        Hold h{i==3 ? other : f.mapper,f.epoch,i==4 ? f.epoch : f.ready,i==5 ? another : f.ticket};
        if (i!=6) assert(f.dma.verifyInitial(h)==kIOReturnNotReady && bus.reads==2);
        f.released();
    }
}

void copyQueueTests();
void copyWindowTests();

int main() {
    IOMapper system;
    IOMapper::gSystem=&system;
    placement();
    rejected();
    pagesAndLeases(false);
    pagesAndLeases(true);
    copyQueueTests();
    copyWindowTests();
    std::puts("GP106 copy mapping: guarded route, direct and buffered views, 106 bad page cases, "
              "12 stale holders, 3 teardown errors. Simulated only.");
}
