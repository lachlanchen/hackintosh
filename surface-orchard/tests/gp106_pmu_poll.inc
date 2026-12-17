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
#ifdef ORCHARD_PMU_DECODE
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
    }
    Polled make() {
        return Polled(device,lease,candidate,chip.grants,loop,gate);
    }
};

static void checkPowerPoll() {
    checkIsolation();
    IOMapper system;
    IOMapper::gSystem=&system;
    Buffer image=romFixture(0,512,true,true,1);
    image.resize(0x90000,0xff);
    Words checks,acquisitions,clears;
    unsigned finish=0,finalRead=0;
    {
        PollRig r(image);
        auto worker=r.make();
        const auto out=worker.run();
        assert(out.state==PP::completed && out.transfer==di::Result::traceComplete);
        assert(!r.locked && r.chip.clears==2 && r.chip.starts==2 && !r.chip.mask);
        assert(!r.chip.grants.stall && !r.chip.grants.nonstall && !r.chip.interrupts);
        assert(r.pci.command==0x402 && !(r.pci.capabilities[0x6a/2]&1));
        for (unsigned i=0;i<r.ops;++i) if (r.trace[2*i]==uint32_t(PO::clear))
            clears.push_back(i);
        assert(clears.size()==2 && r.trace[2*r.ops-4]==0x180 &&
               r.trace[2*r.ops-2]==uint32_t(PO::clearMask));
        checks=r.writeChecks;
        acquisitions=r.writeLocks;
        finish=r.locks;
        finalRead=r.pci.inspect;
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
    for (auto i:{0u,3u,last/2,clears[0],clears[1],last-1,last}) {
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
    std::puts("PPWR polling: 262144 control words, 23 refusals, 37 cutoffs. Synthetic PCI only.");
}
}
