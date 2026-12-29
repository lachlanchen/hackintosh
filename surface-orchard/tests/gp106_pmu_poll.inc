// SPDX-License-Identifier: MIT
#include "gp106_pmu_lock.inc"
#include "../gpu/gp106/PmuPoll.hpp"

namespace {
using Polled=pp::Poll<PowerBus>;

static void disabledMessages(IOPCIDevice &p) {
    p.command=pp::Isolation::command;
    auto *c=p.capabilities;
    c[0x60/2]=0x6801; c[0x62/2]=3;
    c[0x68/2]=0x8005; c[0x6a/2]=0x80;
    c[0x80/2]=0xb410; c[0x82/2]=2;
    c[0xb4/2]=0x0011; c[0xb6/2]=0x4003;
}

static void checkIsolation() {
    static IOPCIDevice p;
    disabledMessages(p);
    auto *c=p.capabilities;
    auto accept=[] {
        pp::Isolation state;
        const bool ok=state.capture(p);
        if (ok) assert(state.matches(p,true) && !state.capture(p));
        else assert(!state.matches(p,false));
        return ok;
    };
    pp::Isolation frozen;
    assert(frozen.capture(p));
    for (unsigned word=0;word<=0xffff;++word) {
        p.command=word;
        assert(accept()==(word==0x402));
        p.command=0x402;
        p.status=word;
        assert(accept()==((word&0xf918)==16));
        p.status=16;
        c[0x6a/2]=word;
        const auto vectors=(word>>1)&7,messages=(word>>4)&7;
        assert(accept()==(word<512 && !(word&1) && vectors<=5 && messages<=vectors));
        assert(frozen.matches(p,true)==(word==0x80));
        c[0x6a/2]=0x80;
        c[0xb6/2]=word;
        assert(accept()==((word&0xb800)==0));
        assert(frozen.matches(p,true)==(word==0x4003));
        c[0xb6/2]=0x4003;
    }
    p.status=24;
    assert(!frozen.matches(p,true) && frozen.matches(p,false));
    p.status=16;
    for (unsigned id=0;id<256;++id) {
        p.head=id;
        assert(accept()==(id==0x60));
        p.head=0x60;
        p.header=id;
        assert(accept()==(id==0 || id==0x80));
        p.header=0;
        c[0x68/2]=0x8000|id;
        assert(accept()==(id==5));
        c[0x68/2]=0x8005;
        c[0x80/2]=(id<<8)|16;
        assert(accept()==(id==0 || id==0xb4));
        c[0x80/2]=0xb410;
    }
    c[0x80/2]=0xb010; // MSI-X overlaps the PCIe link control registers
    c[0xb0/2]=17;
    assert(!accept());
    c[0x80/2]=0xf810;
    c[0xf8/2]=17;
    assert(!accept());
    c[0x80/2]=0xb410;
    c[0xb4/2]=0x6011;
    assert(!accept());
    c[0xb4/2]=0x11;
    c[0x68/2]=0x7805;
    c[0x78/2]=16; c[0x7a/2]=2;
#if defined(ORCHARD_PMU_DECODE) || defined(ORCHARD_NESTED_POLL)
    // The old PCIe version word is now Device Status. A non-fatal
    // error in the relocated capability must block the cold owner.
    assert(!accept());
    c[0x82/2]=0;
#endif
    assert(accept());
    c[0x6a/2]=0x180; // The mask/pending extension would overlap PCIe.
    assert(!accept());
}

struct PollRig final : PowerRig {
    IOSimpleLock gate;
    IOWorkLoop loop;
    explicit PollRig(const Buffer &image,const PowerHardware *shared=nullptr) : PowerRig(image,shared) {
        disabledMessages(pci);
        lease.command=pci.command;
        chip.polled=true;
        bar.pages[0].words[0x140/4]=chip.grants.stall=0;
        bar.pages[0].words[0x144/4]=chip.grants.nonstall=0;
        owner.loop=&loop;
#ifdef ORCHARD_NESTED_POLL
        assert(candidate.preos && !candidate.stoppedDevinitOnly);
        candidate.preos=false;
        candidate.stoppedDevinitOnly=true;
        chip.control=16;
        chip.releaseOnReset=true;
#endif
    }
    Polled make() {
        return Polled(device,lease,candidate,chip.grants,loop,gate);
    }
};

#ifdef ORCHARD_NESTED_POLL
static void checkNestedPoll(const Buffer &image) {
    unsigned writes=0;
    for (unsigned policy=0;policy<4;++policy) {
        PollRig r(image);
        if (!(policy&1)) r.chip.grants.subsystem=PC::leave;
        if (!(policy&2)) r.chip.grants.block=PC::leave;
        auto worker=r.make();
        assert(worker.run().state==PP::completed && !r.locked &&
               r.chip.starts==1 && r.chip.clears==1 && !r.chip.interrupts && !r.chip.mask &&
               !r.chip.grants.stall && !r.chip.grants.nonstall && r.bar.calls==148);
        Chip expected;
        expected.save=true;
        expected.grants.subsystem=r.chip.grants.subsystem;
        expected.grants.block=r.chip.grants.block;
        auto job=selected;
        job.preos=false;
        assert(expected.exercise(r.candidate.image,job).state==PP::completed);
        // The PCI poller, unlike the reference sequence, must leave both
        // interrupt gates closed. Compare those two final writes separately.
        const auto n=expected.ops.size();
        assert(r.trace.size()==n+4 && !std::memcmp(expected.ops.data(),r.trace.data(),n*4));
        assert(r.trace[n]==0x180 && r.trace[n+1]==pp::pmuUnit &&
               r.trace[n+2]==uint32_t(PO::clearMask) && r.trace[n+3]==UINT32_MAX);
#ifdef ORCHARD_PMU_REFERENCE
        Trace source;
        assert(di::replay(r.candidate.image,false,first,source)==di::Result::traceComplete);
        Words nv(source.words.size()+256);
        assert(nvgpu_sequence(source.words.data(),source.words.size(),nv.data(),nv.size(),policy)==n &&
               !std::memcmp(nv.data(),r.trace.data(),n*4));
#endif
        assert(r.pci.searches==2 && r.pci.reads<517412);
        writes+=r.ops;
    }
#ifdef ORCHARD_NESTED_LOAD
    unsigned stopped=0;
    for (auto reg:{PO::instruction,PO::data}) {
        for (auto input:{PI::size,PI::control}) {
            for (unsigned kind=0;kind<12;++kind) {
                PollRig r(image);
                r.watchLoad=uint32_t(reg);
                r.cutInput=uint32_t(input);
                r.cutKind=kind;
                auto worker=r.make();
                assert(worker.run().state==PP::isolated && !r.locked);
                assert(r.interrupted && r.ops==r.cutStore && !r.chip.starts);
                assert(worker.run().state==PP::refused && r.ops==r.cutStore);
                ++stopped;
            }
        }
    }
    std::printf("Nested load: %u interrupted single-word receipts, no later MMIO.\n",stopped);
#endif
    for (unsigned fault=0;fault<6;++fault) {
        PollRig r(image);
        switch (fault) {
        case 0: r.candidate.stoppedDevinitOnly=false; break;
        case 1: r.candidate.preos=true; break;
        case 2: r.chip.control=0; break;
        case 3: r.chip.interrupts=16; break;
        case 4: r.chip.releaseOnReset=false; break;
        case 5: r.chip.resetValue=1; break;
        }
        auto worker=r.make();
        const auto state=worker.run().state;
        assert((fault<4 ? state==PP::refused && !r.ops : state==PP::isolated && r.ops) &&
               !r.chip.starts && !r.chip.clears && !r.locked);
        if (fault<2) assert(!r.pci.reads && !r.bar.calls);
        assert(worker.run().state==PP::refused);
    }
    for (unsigned fault=0;fault<6;++fault) {
        PollRig r(image);
        if (fault<2) r.pci.badSearch=fault+1;
        if (fault==2) r.pci.power=0x8000;
        if (fault==3) r.pci.capabilities[0x8a/2]=0x20;
        if (fault==4) r.pci.capabilities[0x8a/2]=0x01;
        if (fault==5) r.pci.capabilities[0x8a/2]=0x08;
        auto worker=r.make();
        const auto state=worker.run().state;
        if (fault==1) assert(state==PP::isolated && r.chip.starts==1 && r.chip.clears==1);
        else assert(state==PP::refused && !r.ops && !r.bar.calls);
        assert(!r.locked && worker.run().state==PP::refused);
    }
    std::printf("Nested polling: %u writes with 8 cleanup writes, 9 refusals and 3 interruptions.\n",
                writes);
}
#endif

static void checkPowerPoll() {
    checkIsolation();
    IOMapper system;
    IOMapper::gSystem=&system;
#ifdef ORCHARD_NESTED_POLL
    const auto image=syntheticNested();
    checkNestedPoll(image);
    constexpr unsigned launches=1;
#else
    Buffer image=romFixture(0,512,true,true,1);
    image.resize(0x90000,0xff);
    constexpr unsigned launches=2;
#endif
    Words checks,acquisitions,clears;
    unsigned finish=0,finalRead=0;
    {
        PollRig r(image);
        auto worker=r.make();
        const auto out=worker.run();
        assert(out.state==PP::completed && out.transfer==di::Result::traceComplete);
        assert(!r.locked && r.chip.clears==launches && r.chip.starts==launches && !r.chip.mask);
        assert(!r.chip.grants.stall && !r.chip.grants.nonstall && !r.chip.interrupts);
        assert(r.pci.command==0x402 && !(r.pci.capabilities[0x6a/2]&1));
        for (unsigned i=0;i<r.ops;++i) if (r.trace[2*i]==uint32_t(PO::clear))
            clears.push_back(i);
        assert(clears.size()==launches && r.trace[2*r.ops-4]==0x180 &&
               r.trace[2*r.ops-2]==uint32_t(PO::clearMask));
        checks=r.writeChecks;
        acquisitions=r.writeLocks;
        finish=r.locks;
        finalRead=r.pci.inspect;
#ifdef ORCHARD_NESTED_POLL
        std::printf("Nested poll: %u writes, %u guards, %u PCI reads, %u capability searches.\n",
                    r.ops,r.locks,r.pci.reads,r.pci.searches);
#endif
        assert(r.ops==checks.size() && checks.size()==acquisitions.size());
        assert(worker.run().state==PP::refused && r.locks==finish && r.pci.inspect==finalRead);
    }
    for (unsigned i=0;i<23;++i) {
        PollRig r(image);
        auto *m=r.bar.pages[0].words;
        switch (i) {
        case 0: r.lease.command=r.pci.command=2; break;
        case 1: r.pci.command=0x406; break;
        case 2: r.pci.capabilities[0x6a/2]|=1; break;
        case 3: r.pci.capabilities[0xb6/2]|=0x8000; break;
        case 4: r.loop.own=true; break;
        case 5: r.loop.on=true; break;
        case 6: r.owner.loop=nullptr; break;
        case 7: r.owner.active=false; break;
        case 8: r.pci.client=nullptr; break;
        case 9: ++r.epoch; break;
        case 10: r.candidate.ticket=0; break;
        case 11: r.chip.grants.block=PC::unknown; break;
        case 12: r.chip.grants.nonstall=4; break;
        case 13: m[0x100/4]=pp::pmuUnit; break;
        case 14: m[0x104/4]=1; break;
        case 15: m[0x144/4]=16; break;
        case 16: r.chip.mask=0x80; break;
        case 17: r.chip.interrupts=4; break;
        case 18: r.chip.external=1u<<31; break;
        case 19: r.pci.status=24; break;
        case 20: r.pci.power=3; break;
        case 21: r.pci.disturb=2; break;
        case 22: r.pci.parent=nullptr; break;
        }
        auto worker=r.make();
        assert(worker.run().state==PP::refused && !r.ops && !r.locked);
        assert(worker.run().state==PP::refused);
    }
    const auto last=unsigned(checks.size()-1);
    Words cutoffs{0u,3u,last/2,clears.front(),last-1,last};
    if (launches>1) cutoffs.push_back(clears.back());
    for (auto i:cutoffs) {
        for (unsigned kind=0;kind<4;++kind) {
            PollRig r(image);
            auto worker=r.make();
            if (kind==0) r.pci.disturb=checks[i]-1;
            else {
                r.gate.interrupt=acquisitions[i];
                r.gate.owner=&worker;
                if (kind==1) r.gate.callback=[](void *p) { static_cast<Polled *>(p)->revokeLocked(); };
                else if (kind==3) r.gate.callback=[](void *) { rig->fault=12; };
                else r.gate.callback=[](void *) { rig->bar.pages[0].words[0x104/4]=1; };
            }
            const auto out=worker.run();
            assert(out.state==PP::isolated && !r.locked && r.ops==i);
            assert(worker.run().state==PP::refused);
        }
    }
    for (unsigned i=0;i<8;++i) {
        PollRig r(image);
        auto worker=r.make();
        if (i==0) r.fault=11; // No corroborating MC bit
        if (i==1) r.chip.onHalt=4;
        if (i==2) r.chip.whenCleared=1u<<31;
        if (i==3) r.pci.disturb=finalRead-1;
        if (i==4) {
            r.gate.owner=&worker;
            r.gate.interrupt=finish;
            r.gate.callback=[](void *p) { static_cast<Polled *>(p)->revokeLocked(); };
        }
        if (i>=5) r.fault=i+2;
        assert(worker.run().state==PP::isolated && !r.locked);
        if (i<2) assert(r.ops==clears.front() && !r.chip.clears);
        if (i==3 || i==4) assert(r.ops==checks.size());
    }
    {
        PollRig r(image);
        auto worker=r.make();
        pauseHandshake.store(1);
        std::thread stop([&] {
            while (pauseHandshake.load()==1) std::this_thread::yield();
            assert(pauseHandshake.load()==2 && worker.run().state==PP::refused);
            worker.revoke();
            pauseHandshake.store(3);
        });
        auto result=worker.run();
        pauseHandshake.store(4);
        stop.join();
        assert(result.state==PP::isolated && r.chip.starts==1 && !r.chip.clears && !r.locked);
    }
    IOMapper::gSystem=nullptr;
    std::printf("PPWR polling: 262144 control words, 23 refusals, %zu cutoffs. Synthetic PCI only.\n",
                cutoffs.size()*4+9);
}
}
