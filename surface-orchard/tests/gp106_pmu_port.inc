// SPDX-License-Identifier: MIT
#include <cstdlib>
#include "gp106_probe_fixture.hpp"
#include "../gpu/gp106/PmuPort.hpp"

struct PowerBus {
    static unsigned offset(const volatile uint32_t *);
    static uint32_t read(const volatile uint32_t *);
    static void write(volatile uint32_t *,uint32_t);
};
namespace {
namespace fp=orchard::pascal::frame;
struct PowerRig;
static PowerRig *rig;
struct PowerHardware {
    IOPCIDevice &pci;
    IOService &owner;
    IOMapper &mapper;
    uint64_t &epoch;
    bool closed=false;
};
struct PowerRig : pp::Authority {
    IOPCIDevice localPci;
    IOService localOwner;
    IOMapper localMapper;
    uint64_t localEpoch=first.generation;
    IOPCIDevice &pci;
    IOService &owner;
    IOMapper &mapper;
    uint64_t &epoch;
    const unsigned refs;
    fp::Lease lease{epoch,0,0xe0000000,2};
    fp::Device device{pci,owner,mapper,{reinterpret_cast<uintptr_t>(IOMapper::gSystem)},epoch};
    pp::Approval candidate{};
    Chip chip;
    IODeviceMemory &bar=pci.bar;
    bool claimed=false,deny=false,locked=false;
    unsigned fault=0,checks=0,locks=0,stopAt=0,ops=0;
    unsigned markerReads=0;
#ifdef ORCHARD_NESTED_LOAD
    unsigned watchLoad=0,cutInput=0,cutKind=0,cutStore=0;
    bool interrupted=false;
    void changeLoad(unsigned off,uint32_t &value) {
        if (!cutStore || off!=cutInput) return;
        assert(!interrupted && !locked && ops==cutStore);
        interrupted=true;
        switch (cutKind) {
        case 0: value^=4; break;
        case 1: value=UINT32_MAX; break;
        case 2: ++epoch; break;
        case 3: pci.command|=4; break;
        case 4: pci.power=3; break;
        case 5: pci.power=0x8000; break;
        case 6: pci.capabilities[0x60/2]^=0x100; break;
        case 7: pci.observedBar+=0x1000000; break;
        case 8: pci.active=false; break;
        case 9: owner.provider=nullptr; break;
        case 10: mapper.active=false; break;
        case 11: board_clock::origin+=5000000000ULL; break;
        default: std::abort();
        }
    }
#endif
    Words trace,writeLocks;
#ifdef ORCHARD_PMU_POLL
    Words writeChecks;
#endif
    unsigned disruptAt=0,disruption=0;

    explicit PowerRig(const Buffer &image,const PowerHardware *shared=nullptr)
        :pci(shared ? shared->pci : localPci),owner(shared ? shared->owner : localOwner),
         mapper(shared ? shared->mapper : localMapper),epoch(shared ? shared->epoch : localEpoch),
         refs(mapper.refs) {
        assert(!rig && image.size()==0x90000);
        assert(epoch==first.generation && refs==unsigned(shared!=nullptr));
        rig=this;
        board_clock::calls=board_clock::back=0;
        board_clock::step=1;
        board_clock::origin=first.us*1000;
        owner.provider=&pci;
        if (shared) assert(pci.client==(shared->closed ? nullptr : &owner));
        else pci.client=&owner;
        pci.parent=&mapper;
        bar.rom=image.data();
        bar.pages[0].words[0]=0x136000a1;
        bar.pages[0].words[0x140/4]=chip.grants.stall;
        bar.pages[0].words[0x144/4]=chip.grants.nonstall;
        bar.pages[1].words[0x40c/4]=0x100;
        Layout layout{};
        assert(inspect({bar.rom,image.size()},layout)==Result::layoutOnly);
        candidate={epoch,41,{bar.rom,image.size()},layout.version,first.hwcfg,bool(layout.preos.code.bytes)};
    }
    ~PowerRig() {
        assert(rig==this && !locked && mapper.refs==refs && !IOMapper::gSystem->refs);
        for (const auto &m:bar.pages) if (m.acquired) assert(m.unmapped && m.released);
        rig=nullptr;
    }
    bool approval(pp::Approval &a) override {
        assert(!claimed);
        claimed=true;
        a=candidate;
        return !deny;
    }
    bool intact(const pp::Approval &a) override {
        assert(claimed && !locked && a.ticket==41);
        if (++checks==stopAt) ++epoch;
        return epoch==a.generation;
    }
    bool separate(const volatile void *,size_t n) override {
        assert(n==4096);
        return fault!=1;
    }
    pp::Controls *lock(const pp::Approval &) override {
        assert(!locked);
        if (++locks==1 && fault==2) return nullptr;
        if (fault==11 && locks==3) board_clock::origin+=5000000000ULL;
        if (locks==disruptAt) {
            auto &g=chip.grants;
            auto *mc=bar.pages[0].words;
            switch (disruption) {
            case 0: return nullptr;
            case 1: ++epoch; break;
            case 2: ++g.generation; break;
            case 3: g.block=PC::leave; break;
            case 4: g.subsystem=PC::leave; break;
            case 5: g.stall^=8; mc[0x140/4]=g.stall; break;
            case 6: g.nonstall^=8; mc[0x144/4]=g.nonstall; break;
            case 7: mc[0x140/4]^=8; break;
            case 8: mc[0x144/4]^=8; break;
            case 9: board_clock::origin+=5000000000ULL; break;
            default: std::abort();
            }
        }
        locked=true;
        return &chip.grants;
    }
    void unlock(pp::Controls *s) override {
        assert(locked && s==&chip.grants);
        locked=false;
        if (fault==3 && chip.changes) ++epoch;
    }
    bool pause(unsigned us) override {
        assert(!locked);
        if (fault==4) return false;
        board_clock::origin+=uint64_t(us)*1000;
        return chip.delay(us);
    }
    pp::Receipt run() {
        pp::Port<PowerBus> port(device,lease,*this);
        const auto result=port.run();
        const auto n=checks,m=bar.calls;
        assert(port.run().state==PP::refused && n==checks && m==bar.calls);
        assert(!locked && ops==chip.changes && trace.size()==2*ops);
        return result;
    }
};

}

unsigned PowerBus::offset(const volatile uint32_t *p) {
    assert(rig && rig->epoch==first.generation);
    for (auto &m:rig->bar.pages) {
        const auto delta=reinterpret_cast<uintptr_t>(p)-reinterpret_cast<uintptr_t>(m.words);
        if (delta>=4096) continue;
        assert(!(delta&3) && m.acquired && !m.unmapped && !m.released && !m.alias);
        return m.physical-rig->bar.base+unsigned(delta);
    }
    std::abort();
}

uint32_t PowerBus::read(const volatile uint32_t *p) {
    const auto off=offset(p);
#ifdef ORCHARD_NESTED_LOAD
    assert(!rig->interrupted);
#endif
    uint32_t value=0;
    if (off>=pp::page && off<pp::page+4096) {
#ifdef ORCHARD_PMU_POLL
        assert(rig->chip.read(PI(off),value));
#ifdef ORCHARD_NESTED_LOAD
        rig->changeLoad(off,value);
#endif
#else
        assert(!rig->locked && rig->chip.read(PI(off),value));
#endif
        return value;
    }
    if (off==0x2240c) {
        // Change just one guard read and recover before the next sample.
        if (rig->fault==13 && rig->ops && !rig->chip.starts && !rig->markerReads++) return *p|2u;
        if (rig->fault==14 && rig->chip.scratch && ++rig->markerReads==2) return *p;
        return *p|rig->chip.scratch;
    }
#ifdef ORCHARD_PMU_POLL
    if (off==0x100 || off==0x104) {
        assert(rig->locked);
        if (off==0x100 && rig->fault==12) board_clock::origin+=5000000000ULL;
        if (off==0x100 && rig->chip.interrupts && rig->fault!=11) return *p|pp::pmuUnit;
        return *p;
    }
#endif
    if (off==0x140 || off==0x144) assert(rig->locked);
    else assert(!off || off==0x88050 || (off>=0x300000 && off<0x390000));
    return *p;
}

void PowerBus::write(volatile uint32_t *p,uint32_t value) {
    const auto off=offset(p);
    auto &r=*rig;
    ++r.ops;
#ifdef ORCHARD_NESTED_LOAD
    assert(!r.interrupted && !r.cutStore);
    if (off==r.watchLoad) r.cutStore=r.ops;
#endif
    assert(r.locked && (r.writeLocks.empty() || r.writeLocks.back()<r.locks));
    r.writeLocks.push_back(r.locks);
#ifdef ORCHARD_PMU_POLL
    r.writeChecks.push_back(r.pci.inspect);
#endif
    r.trace.push_back(off);
    r.trace.push_back(value);
    if (off>=pp::page && off<pp::page+4096) {
        assert(r.chip.write(PO(off),value));
    } else {
        assert((off==0x160 || off==0x180 || off==0x184) && value==pp::pmuUnit && r.locked);
        r.chip.append(off,value);
        auto *mc=r.bar.pages[0].words;
        auto &word=mc[(off==0x184 ? 0x144 : 0x140)/4];
        if (r.fault!=5) word=off==0x160 ? word|value : word&~value;
        if (r.fault==6) mc[0x144/4]^=8;
#ifdef ORCHARD_PMU_POLL
        r.chip.grants.stall=mc[0x140/4];
        r.chip.grants.nonstall=mc[0x144/4];
#endif
    }
    if (r.fault==7 && r.ops==5) ++r.epoch;
    if (r.fault==8 && r.ops==6) r.pci.power=3;
    if (r.fault==9 && r.ops==8) r.pci.parent=nullptr;
    if (r.fault==10 && r.ops==10) r.bar.pages[2].words[0x50/4]=1;
}

namespace {
#if defined(ORCHARD_NESTED_PORT) && !defined(ORCHARD_NESTED_POLL)
#include "gp106_nested_port.inc"
#elif !defined(ORCHARD_PMU_POLL)
static void checkPowerPort() {
    IOMapper system;
    IOMapper::gSystem=&system;
    unsigned accepted=0,refused=0,cuts=0,ops=0,last=0;
    Words edges;
    for (bool both:{false,true}) {
        Buffer good=romFixture(0,512,true,both,1);
        good.resize(0x90000,0xff);
        for (unsigned policy=0;policy<4;++policy) {
            PowerRig r(good);
            Chip oracle;
            if (!(policy&1)) r.chip.grants.subsystem=PC::leave;
            if (!(policy&2)) r.chip.grants.block=PC::leave;
            oracle.grants=r.chip.grants;
            oracle.save=true;
            auto job=selected;
            job.preos=both;
            assert(oracle.exercise(r.candidate.image,job).state==PP::completed);
            const auto out=r.run();
            assert(out.state==PP::completed && out.transfer==di::Result::traceComplete);
            assert(r.bar.calls==148 && r.trace==oracle.ops && r.chip.starts==(both?2u:1u));
#ifdef ORCHARD_PMU_REFERENCE
            Trace source;
            assert(di::replay(r.candidate.image,both,first,source)==di::Result::traceComplete);
            uint32_t nv[2048]{};
            const auto n=nvgpu_sequence(source.words.data(),source.words.size(),nv,2048,policy);
            assert(n==r.trace.size() && !std::memcmp(r.trace.data(),nv,n*4));
#endif
            assert(r.chip.grants.stall==0x13500001 && r.chip.grants.nonstall==0x0c500043);
            ops+=r.ops;
            last=r.checks;
            if (both && policy==3) edges=r.writeLocks;
            ++accepted;
        }
        for (unsigned glitch:{13u,14u}) {
            PowerRig r(good);
            r.fault=glitch;
            auto result=r.run();
            assert(r.markerReads && result.state==PP::isolated);
            assert(r.chip.starts==unsigned(glitch==14) && !r.chip.clears);
            ++cuts;
        }
        if (!both) continue;
        Buffer changed=good;
        changed.back()^=1;
        for (unsigned n=0;n<35;++n) {
            PowerRig r(good);
            auto &a=r.candidate;
            auto &b=r.bar;
            auto &m=b.pages[0];
            switch (n) {
            case 0: r.deny=true; break;
            case 1: ++a.generation; break;
            case 2: a.ticket=0; break;
            case 3: a.image.p=nullptr; break;
            case 4: --a.image.size; break;
            case 5: --a.version; break;
            case 6: a.preos=false; break;
            case 7: a.hwcfg=0; break;
            case 8: ++a.hwcfg; break;
            case 9: r.mapper.dedicated=false; break;
            case 10: r.pci.command|=4; break;
            case 11: ++r.pci.revision; break;
            case 12: r.epoch++; break;
            case 13: m.words[0]=0; break;
            case 14: m.words[0x140/4]|=pp::pmuUnit; break;
            case 15: m.words[0x144/4]^=1; break;
            case 16: ++m.task; break;
            case 17: ++m.shift; break;
            case 18: --m.extent; break;
            case 19: --m.bytes; break;
            case 20: b.pages[1].alias=reinterpret_cast<uintptr_t>(m.words); break;
            case 21: b.pages[1].words[0x40c/4]=2; break;
            case 22: b.pages[2].words[0x50/4]=1; break;
            case 23: b.rom=changed.data(); break;
            case 24: r.fault=1; break;
            case 25: r.fault=2; break;
            case 26: r.chip.mask=16; break;
            case 27: board_clock::back=9; break;
            case 28: board_clock::step=100000000; break;
            case 29: r.chip.grants.block=PC::unknown; break;
            case 30: r.chip.engine=1; break;
            case 31: b.pages[1].words[0x40c/4]=0xbadf5040; break;
            case 32: b.pages[1].words[0x40c/4]=0xdead0000; break;
            case 33: r.chip.grants.stall=m.words[0x140/4]=0xbadf0000; break;
            case 34: r.chip.grants.nonstall=m.words[0x144/4]=0xdead0000; break;
            }
            assert(r.run().state==PP::refused && !r.ops);
            ++refused;
        }
        for (unsigned i=1;i<=148;++i) {
            for (unsigned mode=0;mode<3;++mode) {
                PowerRig r(good);
                if (mode==0) r.bar.fail=i;
                if (mode==1) r.bar.changed=i;
                if (mode==2) r.bar.failedDrop=i;
                const auto state=r.run().state;
                const auto expected=mode==2 ? PP::isolated : PP::refused;
                if (state!=expected)
                    std::fprintf(stderr,"Mapping %u (%u), mode %u: got %u\n",i,r.bar.calls,mode,unsigned(state));
                assert(state==expected);
                assert(bool(r.ops)==(mode==2 && (i<=3 || i==148)));
                ++cuts;
            }
        }
        for (unsigned f=3;f<=10;++f) {
            PowerRig r(good);
            r.fault=f;
            assert(r.run().state==PP::isolated && r.ops);
            ++cuts;
        }
        {
            PowerRig r(good);
            r.fault=11;
            assert(r.run().state==PP::isolated && r.locks==3 && !r.ops);
            ++cuts;
        }
        // Use actual acquisition ordinals, including both route and firmware
        // stores. A changed grant must prevent the selected store itself.
        assert(edges.size()>32);
        const unsigned count=unsigned(edges.size());
        for (unsigned at:{0u,1u,2u,3u,11u,count/3,count/2,count-2,count-1})
            for (unsigned why=0;why<10;++why) {
                PowerRig r(good);
                r.disruptAt=edges[at];
                r.disruption=why;
                const auto out=r.run();
                assert(out.state==PP::isolated && r.ops==at && r.locks==edges[at]);
                ++cuts;
            }
        assert(last>=64);
        for (unsigned i=1;i<=last;i+=last/64) {
            PowerRig r(good);
            r.stopAt=i;
            const auto out=r.run();
            assert(out.state==(r.ops ? PP::isolated : PP::refused));
            ++cuts;
        }
    }
    IOMapper::gSystem=nullptr;
    std::printf("PPWR port: %u model runs, %u matched bus writes, %u initial refusals, %u interruptions. No device.\n",
                accepted,ops,refused,cuts);
}
#endif
}
