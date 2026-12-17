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
    assert(p.engineMask==0x200000 && p.enabled==f.memory.enabled);
    // Valid generic TOP layouts can exceed the GP106 status arrays.
    for (unsigned id=6;id<16;++id) {
        auto e=f.evidence;
        for (auto *s:{&e.first,&e.second}) {
            s->device[3]=(s->device[3]&~(15u<<21))|(id<<21);
            s->runMask[3]=1u<<id;
        }
        route::Lane lane{};
        assert(route::dedicatedCopy(e.first,e.second,f.index,p.slots,lane) && lane.list==id);
        Placement unused{};
        assert(place(f.memory,e,f.grant,f.index,unused)==(id==6));
        if (id>6) {
            Fixture invalid;
            invalid.evidence=e;
            assert(invalid.prepare()==kIOReturnBadArgument && !bus.allocations && !bus.commands);
            invalid.released();
        }
    }
    for (unsigned engine=8;engine<15;++engine) {
        auto e=f.evidence;
        e.first.device[3]=e.second.device[3]=0x80602a36u|(engine<<26);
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
    for (int i=0;i<23;++i) {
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
        case 19: m.enabled.mc^=0x200000; break;
        case 20: m.enabled.pb^=8; break;
        case 21: e.first.device[3]=e.second.device[3]=0x84602a32; break;
        case 22: e.first.device[3]=e.second.device[3]=0x84600c36; break;
        }
        p.ticket=100;
        assert(!place(m,e,g,instance,p) && p.ticket==100);
    }
}

static void pools() {
    Fixture f;
    auto &e=f.evidence;
    e.routes={}; // The cached decode is not authority to allocate.
    constexpr uint64_t unit=65536, base=(1ull<<32)-6*unit;
    static_assert(Pool::unit==unit);
    Selection s{0,0,0};
    frame::Grant out{};
    const auto fit=[&](const Pool &p) {
        return allocate(f.memory,e,p,s,f.index,out);
    };
    for (bool ecc:{false,true}) {
        f.memory.first.sizeWord=f.memory.second.sizeWord=ecc ? 0x40000307u : 0x307u;
        const uint64_t ceiling=(ecc ? 5248ull : 5632ull)<<20;
        Pool p{f.epoch,f.ticket,{ceiling-33*unit,33*unit},0,{}};
        assert(fit(p) && out.extent.bytes==33*unit && out.extent.offset==p.extent.offset);
        Placement verified{};
        assert(place(f.memory,e,out,f.index,verified));
        out.extent.offset+=page;
        assert(!place(f.memory,e,out,f.index,verified));
        p.extent.offset+=unit;
        assert(!fit(p));
        p.extent={4*unit,33*unit};
        assert(fit(p) && out.extent.offset==4*unit);
        p.extent.offset-=unit;
        assert(!fit(p));
    }
    Pool p{f.epoch,f.ticket,{base,96*unit},2,{{base+33*unit,unit},{base+35*unit,unit}}};
    assert(fit(p) && out.extent.offset==base);
    for (unsigned i=0;i<18;++i) {
        auto bad=p;
        switch (i) {
        case 0: ++bad.generation; break;
        case 1: bad.ticket=0; break;
        case 2: bad.extent.bytes=UINT64_MAX-unit+1; break;
        case 3: bad.extent.offset=UINT64_MAX-unit+1; break;
        case 4: ++bad.extent.offset; break;
        case 5: --bad.extent.bytes; break;
        case 6: bad.count=Pool::maximum+1; break;
        case 7: bad.held[0].offset=base-unit; break;
        case 8: bad.held[1].offset=base+96*unit; break;
        case 9: bad.held[1].offset=base+32*unit; break;
        case 10: bad.held[1].offset=bad.held[0].offset; break;
        case 11: bad.held[0].bytes=3*unit; break;
        case 12: bad.held[1].bytes=0; break;
        case 13: ++bad.held[1].offset; break;
        case 14: --bad.held[1].bytes; break;
        case 15: bad.held[1].bytes=UINT64_MAX-unit+1; break;
        case 16: bad.held[Pool::maximum-1].offset=unit; break;
        case 17: bad.held[Pool::maximum-1].bytes=unit; break;
        }
        out.ticket=99;
        assert(!fit(bad) && out.ticket==99);
    }
    p.count=Pool::maximum;
    for (unsigned i=0;i<p.count;++i) p.held[i]={base+i*unit,unit};
    assert(fit(p) && out.extent.offset==base+16*unit);
    for (unsigned channels=1;channels<=4096;channels*=2) {
        e.first.channels=e.second.channels=channels;
        s={channels-1,channels-1,0};
        const unsigned need=(channels*512+8192+65535)/65536;
        // Reference search in individual units, independent of extent arithmetic.
        for (unsigned mask=0;mask<4096;++mask) {
            Pool input{f.epoch,f.ticket,{base,12*unit},0,{}};
            for (unsigned i=0;i<12;++i)
                if ((mask>>i)&1) input.held[input.count++]={base+i*unit,unit};
            unsigned start=0;
            for (;start+need<=12;++start) {
                unsigned end=start;
                while (end<start+need && !((mask>>end)&1)) ++end;
                if (end==start+need) break;
            }
            out.ticket=99;
            const bool ok=fit(input);
            assert(ok==(start+need<=12));
            if (ok) {
                assert(out.generation==f.epoch && out.ticket==f.ticket && out.channels==channels);
                assert(out.channel==channels-1 && out.group==channels-1 && !out.runQueue);
                assert(out.extent.offset==base+start*unit && out.extent.bytes==need*unit);
            } else assert(out.ticket==99);
        }
    }
    std::puts("GP106 guarded allocation: 53248 layouts, 18 malformed ledgers, both capacity limits.");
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

static void controls() {
    for (int i=0;i<27;++i) {
        Fixture f;
        auto &c=bus.controls;
        switch (i) {
        case 0: c.failBuffer=true; break;
        case 1: c.failCommand=true; break;
        case 2: c.failAttach=true; break;
        case 3: c.failPublish=true; break;
        case 4: c.buffered=true; break;
        case 5: c.first=0; break;
        case 6: ++c.first; break;
        case 7: c.first=(1ull<<40)-4*page; break;
        case 8: c.first=bus.first+8*page; break;
        case 9: c.physical=bus.cpuPage(0); break;
        case 10: f.mapper.page=8192; break;
        case 11: bus.failBuffer=true; break;
        case 12: bus.failReference=true; break;
        case 13: bus.failRead=1; break;
        case 14: bus.sameHost=8; break;
        case 15: bus.splitPage=3; break;
        case 16: ++f.epoch; break;
        case 17: ++f.ready; break;
        case 18: ++f.evidence.first.ordinal; break;
        case 19: ++f.index; break;
        case 20: f.memory.enabled.pb=0; break;
        case 21: f.tag=0; break;
        default:
            for (auto *s:{&f.evidence.first,&f.evidence.second}) {
                if (i==22) s->device[6]=10|(9u<<15);
                if (i==23) s->device[6]=6|(21u<<9);
                if (i==24) s->device[1]|=25u<<3;
                if (i==25) s->device[3]&=~8u;
                if (i==26) s->device[4]&=~4u;
            }
        }
        assert(f.prepareSystem()!=kIOReturnSuccess && !f.cleanup);
        if (i>=22) assert(!bus.bufferRequests && !c.bufferRequests);
        f.released();
    }
    for (int i=0;i<3;++i) for (int mode=0;mode<8;++mode) {
        Fixture f;
        auto &c=bus.controls;
        if (mode==0) c.badSegment=i;
        if (mode==1) c.shiftSegment=i;
        if (mode==2) c.duplicateSegment=i?i:1;
        if (mode==3) c.shortPage=i;
        if (mode==4) c.splitPage=i;
        if (mode==5) c.sameHost=i?i:1;
        if (mode<6) assert(f.prepareSystem()!=kIOReturnSuccess && !f.cleanup);
        else {
            assert(!f.prepareSystem() && !f.cleanup);
            if (mode==6) c.badCpu=i;
            else c.shiftSegment=i;
            assert(f.dma.verifyInitial(f.hold)==kIOReturnIOError);
            assert(f.dma.verifyInitial(f.hold)==kIOReturnNotReady);
        }
        f.released();
    }
    for (int i=0;i<12;++i) {
        Fixture f;
        assert(!f.prepareSystem() && !f.cleanup);
        if (i<3) bus.controls.movePage=i;
        else bus.movePage=i-3;
        assert(f.dma.verifyInitial(f.hold)==kIOReturnIOError);
        f.released();
    }
    for (int i=0;i<4;++i) {
        Fixture f(true);
        auto &c=bus.controls;
        c.first=(1ull<<40)-5*page;
        assert(!f.prepareSystem() && !f.cleanup);
        assert(!f.dma.verifyInitial(f.hold) && c.mapper==&f.mapper && c.writes==1 && c.walks==3);
        c.failDetach=i==1;
        c.failComplete=i>=2;
        bus.failDetach=i==3;
        f.released(i==2?kIOReturnNoResources:(i?kIOReturnBusy:kIOReturnSuccess));
    }
    std::puts("GP106 host controls: 3 direct pages, 58 refusals and 4 release paths. Simulated only.");
}

void copyQueueTests();
void copyWindowTests();

int main() {
    IOMapper system;
    IOMapper::gSystem=&system;
    placement();
    pools();
    rejected();
    pagesAndLeases(false);
    pagesAndLeases(true);
    controls();
    copyQueueTests();
    copyWindowTests();
    std::puts("GP106 copy mapping: guarded route, direct and buffered views, 106 bad page cases, "
              "12 stale holders, 3 teardown errors. Simulated only.");
}
