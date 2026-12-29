// SPDX-License-Identifier: MIT
#include "../gpu/gp106/PmuDecode.hpp"

namespace {
using Cold=pp::Decode<PowerBus>;

struct ColdRig {
    PollRig p;
    IOLock serial;
    Words transitions;
    unsigned fault=0,when=0;
#ifdef ORCHARD_PMU_POST
    unsigned event=0,trigger=0,checks[6]{};
    Cold *pending=nullptr;
    orchard::DomainLease<IOMapper> domain;
    ~ColdRig() { domain.retire(); }
    void setupPost();
#endif

    explicit ColdRig(const Buffer &image,const PowerHardware *shared=nullptr) : p(image,shared) {
#ifdef ORCHARD_PMU_POST
        setupPost();
#endif
        auto &pci=p.pci;
        pci.command=0;
        pci.decodeOwner=this;
        pci.changeCommand=[](IOPCIDevice &dev,uint16_t next) {
            auto &r=*static_cast<ColdRig *>(dev.decodeOwner);
            assert(&r.p.pci==&dev && !r.p.locked);
            assert(r.serial.holder==std::this_thread::get_id());
            constexpr uint16_t words[]={0,0x400,0x402,0x400,0};
            const auto n=r.transitions.size();
            assert(n<4 && words[n]==dev.command && words[n+1]==next);
            assert(!(next&5) && dev.status==16 && !dev.power);
            if (n<2) assert(!r.p.bar.calls && !r.p.ops);
            else for (const auto &page:r.p.bar.pages) assert(!page.acquired || page.released);
            r.transitions.push_back(next);
            if (r.when!=n+1) {
                dev.command=next;
                return;
            }
            if (!r.fault) return; // Ignored write
            dev.command=next;
            switch (r.fault) {
            case 1: dev.command|=4; break;
            case 2: dev.status|=8; break;
            case 3: dev.capabilities[0x6a/2]|=1; break;
            case 4: dev.capabilities[0x8a/2]=32; break;
            case 5: dev.capabilities[0xb6/2]^=1; break;
            case 6: dev.power=3; break;
            case 7: ++r.p.epoch; break;
            case 8: dev.parent=nullptr; break;
            case 9: dev.active=false; break;
            case 10: board_clock::origin+=8000000000ULL; break;
            case 11: board_clock::back=board_clock::calls+1; break;
            case 12: board_clock::origin+=6000000000ULL; break;
            case 13: board_clock::origin+=7999999000ULL; break;
            default: std::abort();
            }
        };
    }
#ifdef ORCHARD_PMU_POST
    struct Job {
        Cold worker;
        const orchard::DomainLease<IOMapper> &domain;
        fp::Survey output{fp::Observation::None,99,98,{}};
        pp::Receipt run() { return worker.run(output,domain); }
        void revoke() { worker.revoke(); }
    };
    Job make() {
        return {Cold(p.device,p.lease,p.candidate,p.chip.grants,p.loop,p.gate,serial),domain};
    }
#else
    Cold make() {
        return Cold(p.device,p.lease,p.candidate,p.chip.grants,p.loop,p.gate,serial);
    }
#endif
};

#ifdef ORCHARD_PMU_POST
#include "gp106_pmu_post.inc"
#ifdef ORCHARD_PMU_ROUTES
#include "gp106_post_routes.inc"
#endif
#endif

// The configuration clock starts before the port exists. A two-second
// delay under the store gate can exhaust only the enclosing deadline.
static bool coldBudget(const Buffer &image,const Words &locks) {
    for (unsigned kind=0;kind<2;++kind) {
        const unsigned end=unsigned(locks.size()-1);
        for (unsigned n : {0u,1u,end/2,end}) {
            ColdRig r(image);
            r.when=2;
            r.fault=12;
            auto &gate=r.p.gate;
            gate.interrupt=locks[n];
            gate.owner=&r;
            gate.callback=kind ? +[](void *) { board_clock::origin-=2; } :
                                 +[](void *) { board_clock::origin+=2000000000ULL; };
            auto worker=r.make();
            if (worker.run().state!=PP::isolated || r.p.ops!=n || r.transitions.size()!=2 ||
                worker.run().state!=PP::refused) {
                std::fprintf(stderr,"Cold budget %u: %u stores allowed, %u observed, %zu transitions\n",
                             kind,n,r.p.ops,r.transitions.size());
                return false;
            }
        }
    }
    ColdRig r(image);
    r.when=2;
    r.fault=13;
    auto worker=r.make();
    return worker.run().state==PP::isolated && !r.p.ops && r.transitions.size()==2 &&
           r.p.bar.calls>0 && r.p.bar.calls<147;
}

static void checkPowerDecode() {
    IOMapper system;
    IOMapper::gSystem=&system;
#ifdef ORCHARD_NESTED_DECODE
    const auto image=syntheticNested();
    constexpr unsigned launches=1;
    unsigned powerChecks=0;
#else
    auto image=romFixture(0,512,true,true,1);
    image.resize(0x90000,0xff);
    constexpr unsigned launches=2;
#endif
    const Words complete{0x400,0x402,0x400,0};
    unsigned writes=0;
    Words locks;
    for (unsigned kind=0;kind<2;++kind) {
        ColdRig r(image);
        if (kind) {
            // Three capabilities, no MSI-X.
            auto *c=r.p.pci.capabilities;
            std::memset(c+0x78/2,0,sizeof(r.p.pci.capabilities)-0x78);
            c[0x68/2]=0x7805; c[0x78/2]=16; c[0x7a/2]=2;
        }
        auto worker=r.make();
        auto answer=worker.run();
        if (answer.state!=PP::completed)
            std::fprintf(stderr,"layout %u stopped after %zu commands, %u maps and %u PPWR writes\n",
                         kind,r.transitions.size(),r.p.bar.calls,r.p.ops);
        assert(answer.state==PP::completed && answer.transfer==di::Result::traceComplete);
#ifdef ORCHARD_PMU_POST
        assert(r.p.bar.calls==151 && worker.output.state==fp::Observation::Complete);
        assert(worker.output.present==4 && worker.output.unshared==4);
        assert(orchard_paths_valid(worker.output.paths,4));
        assert(worker.output.size.first.sizeWord==0x307 && worker.output.size.second.ordinal==2);
        const auto &after=worker.output.post;
        assert(after.domain==&r.domain && r.domain.same(r.p.mapper) && after.parkedNs);
        assert(after.service==21 && after.endpoint==22 && after.generation==r.p.epoch && after.ordinal==2);
        assert(after.boot0==0x136000a1 && after.sizeWord==0x307 && after.base==r.p.lease.base);
        assert(after.posted==0x102 && after.mc==0x2030112c && after.pb==10);
        assert(!std::memcmp(after.devices,r.p.bar.pages[5].words+0x700/4,sizeof(after.devices)));
#endif
        assert(!r.p.pci.command && r.p.chip.starts==launches && r.p.chip.clears==launches);
#ifdef ORCHARD_NESTED_DECODE
        assert(!r.p.chip.mask && !r.p.chip.interrupts);
        assert(!kind || powerChecks==r.p.pci.searches);
        powerChecks=r.p.pci.searches;
#ifdef ORCHARD_NESTED_POST
        assert(powerChecks==79 && r.p.bar.calls==151);
#ifdef ORCHARD_NESTED_LOAD
        // The generated Surface layout has 63 blocks of IMEM and three
        // distinct DMEM payloads. Save ten config reads per data word.
        unsigned code=0,data=0;
        for (size_t n=0;n<r.p.trace.size();n+=2) {
            if (r.p.trace[n]==uint32_t(PO::instruction)) ++code;
            if (r.p.trace[n]==uint32_t(PO::data)) ++data;
        }
        assert(code==63*64 && data==324+365+4982 && r.p.ops==9792);
        if (!kind) assert(r.p.pci.reads+10*(code+data)==480240);
#else
        if (!kind) assert(r.p.pci.reads==480240);
#endif
#else
        assert(powerChecks==10 && r.p.bar.calls==148);
#endif
        if (!kind) std::printf("Nested decode: %u PCI reads for 4 changes and %u power checks.\n",
                               r.p.pci.reads,r.p.pci.searches);
#endif
        assert(r.p.ops && (!writes || writes==r.p.ops));
        writes=r.p.ops;
        if (!kind) locks=r.p.writeLocks;
        worker.revoke();
        assert(worker.run().state==PP::refused && r.transitions==complete);
    }
    assert(locks.size()==writes && coldBudget(image,locks));
#ifdef ORCHARD_NESTED_DECODE
    for (unsigned failure=1;failure<=powerChecks;++failure) {
        ColdRig r(image);
        r.p.pci.badSearch=failure;
        auto worker=r.make();
        const auto state=worker.run().state;
        assert(state==(failure==1 ? PP::refused : PP::isolated));
        // Post samples add checks between polling and the last two edges.
        const unsigned count=failure<=4 ? failure/2 :
                             failure<=powerChecks-4 ? 2 : (failure+8-powerChecks)/2;
        assert(r.transitions==Words(complete.begin(),complete.begin()+count));
        assert(r.p.pci.searches==failure && r.p.ops==(failure>5 ? writes : 0));
#ifdef ORCHARD_NESTED_POST
        assert(worker.output.state==fp::Observation::None && worker.output.present==99 &&
               !worker.output.post.domain && !worker.output.post.parkedNs);
        for (const auto &page:r.p.bar.pages) assert(!page.acquired || (page.released && page.unmapped));
#endif
        assert(!r.p.locked && worker.run().state==PP::refused && r.p.pci.searches==failure);
    }
    for (unsigned i=0;i<2;++i) {
        ColdRig r(image);
        if (i) r.p.candidate.preos=true;
        else r.p.candidate.stoppedDevinitOnly=false;
        auto worker=r.make();
        assert(worker.run().state==PP::refused && r.transitions.empty() && !r.p.pci.reads && !r.p.ops);
    }
    std::printf("Nested decode: %u power-search mismatches and 2 non-DEVINIT approvals stopped.\n",powerChecks);
#endif
#ifdef ORCHARD_PMU_POST
    verifyPost(image,writes);
#ifdef ORCHARD_PMU_ROUTES
    verifyPostRoutes(image,writes);
#endif
#endif
    for (unsigned i=0;i<30;++i) {
        ColdRig r(image);
        auto &p=r.p.pci;
        switch (i) {
        case 0: p.command=0x400; break;
        case 1: p.command=2; break;
        case 2: p.command=0x402; break;
        case 3: p.command=4; break;
        case 4: p.command=1; break;
        case 5: p.command=0xffff; break;
        case 6: p.power=0x8000; break;
        case 7: p.power=3; break;
        case 8: p.status=24; break;
        case 9: p.capabilities[0x6a/2]|=1; break;
        case 10: p.capabilities[0xb6/2]|=0x8000; break;
        case 11: p.capabilities[0x8a/2]=2; break;
        case 12: p.capabilities[0x8a/2]=32; break;
        case 13: ++p.revision; break;
        case 14: p.parent=nullptr; break;
        case 15: p.active=false; break;
        case 16: p.client=nullptr; break;
        case 17: p.bar.shift=4096; break;
        case 18: r.p.loop.own=true; break;
        case 19: r.p.owner.loop=nullptr; break;
        case 20: r.p.candidate.image.size=0x80000; break;
        case 21: r.p.candidate.ticket=0; break;
        case 22: ++r.p.candidate.version; break;
        case 23: ++r.p.epoch; break;
        case 24: r.p.candidate.hwcfg=0; break;
        case 25: r.p.chip.grants.nonstall=2; break;
        case 26: r.p.chip.grants.block=PC::unknown; break;
        case 27: r.p.lease.command=2; break;
        case 28: p.disturb=3; break;
        }
        auto worker=r.make();
        if (i==29) worker.revoke();
        assert(worker.run().state==PP::refused && worker.run().state==PP::refused);
        assert(r.transitions.empty() && !p.bar.calls && !r.p.ops);
    }
    for (unsigned phase=1;phase<=4;++phase) {
        for (unsigned kind=0;kind<12;++kind) {
            ColdRig r(image);
            r.when=phase;
            r.fault=kind;
            auto worker=r.make();
            assert(worker.run().state==PP::isolated && worker.run().state==PP::refused);
#ifdef ORCHARD_PMU_POST
            assert(worker.output.state==fp::Observation::None && worker.output.present==99);
#endif
            assert(r.transitions==Words(complete.begin(),complete.begin()+phase));
            assert(r.p.ops==(phase<=2 ? 0 : writes));
        }
    }
    {
        ColdRig r(image);
        Buffer changed=image;
        changed.back()^=1;
        r.p.bar.rom=changed.data();
        auto worker=r.make();
        assert(worker.run().state==PP::refused && !r.p.ops && r.p.bar.calls==147);
        assert(!r.p.pci.command && r.transitions==complete);
    }
    {
        ColdRig r(image);
        r.p.bar.failedDrop=5;
        auto worker=r.make();
        assert(worker.run().state==PP::isolated && !r.p.ops && r.transitions.size()==2);
    }
    {
        ColdRig r(image);
        auto worker=r.make();
        pauseHandshake.store(1);
        std::thread revoke([&] {
            while (pauseHandshake.load()==1) std::this_thread::yield();
            assert(pauseHandshake.load()==2 && worker.run().state==PP::refused);
            worker.revoke();
            pauseHandshake.store(3);
        });
        const auto outcome=worker.run();
        pauseHandshake.store(4);
        revoke.join();
        assert(outcome.state==PP::isolated && r.transitions.size()==2);
        assert(r.p.chip.starts==1 && !r.p.chip.clears && !r.p.locked);
    }
    IOMapper::gSystem=nullptr;
    std::printf("PPWR cold decode: 2 round trips, %u PPWR writes each, 30 refusals, "
                "48 interrupted transitions, 9 clock cutoffs, changed ROM, failed unmap and revocation. Synthetic only.\n",writes);
}
}
