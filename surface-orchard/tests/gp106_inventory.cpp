// SPDX-License-Identifier: MIT
#include "gp106_probe_fixture.hpp"
#include "../gpu/gp106/FrameProbe.hpp"
#include <cstdio>
#include <initializer_list>

using namespace orchard::pascal;
using namespace orchard::pascal::frame;
namespace {
struct Fixture {
    IOPCIDevice pci;
    IOService owner;
    IOMapper mapper;
    uint64_t epoch=7;
    Lease lease{epoch,0,0xe0000000,2};
    Device device{pci,owner,mapper,{reinterpret_cast<uintptr_t>(IOMapper::gSystem)},epoch};
    uint32_t *id=pci.bar.pages[0].words,*status=pci.bar.pages[1].words+0x40c/4;
    uint32_t *table=pci.bar.pages[1].words+0x700/4,*size=pci.bar.pages[2].words+0xce0/4;
#ifdef ORCHARD_ENGINE_PATHS
    uint32_t resultWord=0;
#endif

    Fixture() {
#ifdef ORCHARD_PMU_FENCED
        pci.statusEpoch=&epoch;
        board_clock::calls=board_clock::back=0;
        board_clock::step=1;
#endif
        pci.client=&owner;
        pci.parent=&mapper;
        owner.provider=&pci;
        pci.bar.inventory=true;
        *id=0x136000a1;
        *status=0x102;
        table[0]=0x80000032; table[1]=0x80104001; table[2]=3;
        table[3]=0x84600032; table[4]=0x88104001; table[5]=0x4f;
#ifdef ORCHARD_ENGINE_PATHS
        id[0x200/4]=0x2030112c;
        id[0x204/4]=0xa;
        table[0]|=4|(12u<<9);
        table[3]|=4|(21u<<9);
#endif
        *size=0x307;
    }
    void check(Observation state=Observation::None,unsigned unshared=4) {
        Survey result{Observation::UnknownTable,99,13,{}};
        result.size.first.generation=41;
        InventoryProbe probe;
        const bool ok=probe.take(device,lease,result);
        if (ok!=(state!=Observation::None))
            std::fprintf(stderr,"Expected %u, got %u; maps %u, checks %u, altered %u, lost %u\n",
                         unsigned(state),ok?unsigned(result.state):0,pci.bar.calls,pci.checks,
                         pci.changeAt,pci.loseAt);
        assert(ok==(state!=Observation::None));
        const auto calls=pci.bar.calls,checks=pci.checks;
        assert(!probe.take(device,lease,result) && pci.checks==checks && pci.bar.calls==calls);
        assert(!mapper.refs && !IOMapper::gSystem->refs);
        for (const auto &page:pci.bar.pages)
            assert(page.acquired==page.unmapped && page.acquired==page.released);
        if (state==Observation::None) {
            assert(result.state==Observation::UnknownTable && result.present==99 &&
                   result.unshared==13 && result.size.first.generation==41);
            return;
        }
        assert(result.state==state);
#ifdef ORCHARD_ENGINE_PATHS
        resultWord=result.paths;
        assert(state==Observation::NeedsInit ? !resultWord : orchard_paths_valid(resultWord,result.present));
#endif
        if (state!=Observation::Complete) {
            assert(calls==2 && !result.present && !result.unshared &&
                   !result.size.first.generation && !result.size.second.generation);
            return;
        }
        Capacity checked{};
        assert(calls==3 && result.present==4 && result.unshared==unshared);
        assert(capacity(result.size.first,result.size.second,checked));
        assert(result.size.first.generation==epoch && result.size.first.ordinal==lease.previous+1);
        assert(result.size.second.sizeWord==*size && checked.nominal==(6144ull<<20));
    }
};
}

int main() {
    IOMapper system;
    IOMapper::gSystem=&system;
    Fixture good;
    good.check(Observation::Complete);
    const auto n=good.pci.checks;
#ifdef ORCHARD_PMU_FENCED
    for (unsigned i=1;i<=good.pci.statusCalls;++i) {
        Fixture f;
        f.pci.revokeAt=i;
        f.check();
        assert(f.epoch==8 && f.pci.statusCalls==i && !f.pci.afterLoss);
    }
    for (unsigned i=1;i<=n;++i) {
        Fixture f;
        f.pci.changeAt=i;
        f.pci.changeEpoch=&f.epoch;
        f.check();
        assert(f.epoch==8 && !f.pci.afterLoss);
    }
    {
        Fixture f;
        board_clock::step=250000000;
        f.check();
        assert(!f.pci.statusCalls && !f.pci.checks);
    }
    printf("Inventory lease: %u interrupted calls. No PCI operation after revocation.\n",
           n+good.pci.statusCalls);
#endif
#ifdef ORCHARD_ENGINE_PATHS
    assert(good.resultWord==0xa1ffa444);
    for (unsigned bits=0;bits<4;++bits) {
        Fixture f;
        if (bits&1) f.id[0x200/4]^=0x200000;
        if (bits&2) f.id[0x200/4]^=0x1000;
        f.check(Observation::Complete);
        assert(f.resultWord==(0xa1ffa444u^(bits&1?64u:0u)^(bits&2?1u<<23:0u)));
    }
    for (unsigned i=0;i<2;++i) {
        Fixture f;
        f.id[(0x200+i*4)/4]=UINT32_MAX;
        f.check();
        assert(f.pci.bar.calls==2);
        for (unsigned at:{8+3*(top::entries/8),n-6}) {
            Fixture changed;
            changed.pci.changeWord=changed.id+(0x200+i*4)/4;
            changed.pci.changeAt=at;
            changed.check();
            assert(changed.pci.checks>=at);
        }
    }
    {
        Fixture f;
        f.table[0]=*f.size=UINT32_MAX; // neither may be read with PFB disabled
        f.id[0x200/4]^=0x100000;
        f.check(Observation::UnknownTable);
        assert(f.resultWord==0xa12fa000);
    }
    {
        Fixture f;
        f.id[0x200/4]=f.id[0x204/4]=UINT32_MAX;
        *f.status=0;
        f.check(Observation::NeedsInit);
    }
    {
        Fixture f;
        f.id[0x204/4]=16;
        f.check();
        assert(f.pci.bar.calls==2);
    }
    std::puts("GP106 paths: 13 enable, power loss and read-order cases. Read-only model.");
#endif
    Fixture shared;
    shared.table[3]=0x84000032;
    shared.lease.command=shared.pci.command=0x402;
    shared.lease.previous=UINT64_MAX-2;
    *shared.size|=1u<<30;
    shared.check(Observation::Complete,0);
    for (unsigned i=1;i<=n;++i) for (unsigned j=0;j<2;++j) {
        Fixture f;
        if (!j) f.pci.loseAt=i;
        else {
            f.pci.changeAt=i;
            f.pci.changeEpoch=&f.epoch;
        }
        f.check();
        assert(f.pci.checks==i);
    }
    for (unsigned i=0;i<3;++i) for (unsigned j=0;j<12;++j) {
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
        case 11: page.alias=i ? bar.pages[0].getVirtualAddress() : page.getVirtualAddress()+8; break;
        }
        f.check();
        assert(bar.calls==(j==4 ? 3 : i+1));
    }
    for (unsigned i=0;i<67;++i) {
        Fixture f;
        f.pci.changeWord=i<64 ? f.table+i : i==64 ? f.id : i==65 ? f.status : f.size;
        // First sample complete; the second must see every mutation.
        f.pci.changeAt=i==66 ? n-6 : 8+3*(top::entries/8);
        f.check();
        assert(f.pci.checks>=f.pci.changeAt && f.pci.bar.calls==(i==66?3u:2u));
    }
    for (unsigned i=0;i<64;++i) {
        Fixture f;
        f.table[i]=UINT32_MAX;
        f.check();
        assert(f.pci.bar.calls==2);
    }
    for (unsigned i=0;i<13;++i) {
        Fixture f;
        switch (i) {
        case 0: f.lease.command=f.pci.command=6; break;
        case 1: f.pci.power=3; break;
        case 2: ++f.epoch; break;
        case 3: f.lease.previous=UINT64_MAX-1; break;
        case 4: f.mapper.page=16384; break;
        case 5: *f.id=0x136000a0; break;
        case 6: *f.status=UINT32_MAX; break;
        case 7: *f.status=0; f.table[0]=UINT32_MAX; break;
        case 8: *f.status=0xfffffffd; break;
        case 9: f.table[5]=0; break;
        case 10: std::memset(f.table,0,64*4); break;
        case 11: *f.size=UINT32_MAX; break;
        case 12: *f.size=0; break;
        }
        f.check(i==7 || i==8 ? Observation::NeedsInit :
                i==9 || i==10 ? Observation::UnknownTable : Observation::None);
        assert(f.pci.bar.calls==(i<5?0u:i<6?1u:i<11?2u:3u));
    }
    std::printf("GP106 inventory: %u state losses, 36 map faults, 67 unstable words, "
                "64 missing words. Simulated only.\n",2*n);
}
