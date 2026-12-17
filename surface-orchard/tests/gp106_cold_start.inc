// SPDX-License-Identifier: MIT
#include "gp106_cold_fixture.hpp"
#ifdef ORCHARD_COLD_JOB
#include "gp106_cold_job.inc"
#endif

static void checkColdAliases() {
    Buffer image=romFixture(0,512,true,true,1);
    image.resize(0x90000,0xff);
    for (bool early:{true,false}) for (bool record:{true,false}) {
        ColdRig r(image);
        alignas(4096) orchard::pascal::ColdTicket ticket(r.p.pci,r.p.owner);
        alignas(4096) fp::Survey output{};
        output.present=99;
        auto task=r.make();
        r.p.bar.pages[early ? 0 : 6].alias=record ? reinterpret_cast<uintptr_t>(&ticket) :
                                                 reinterpret_cast<uintptr_t>(&output);
        auto status=task.worker.run(output,r.domain,&ticket);
        if (early) {
            assert(status.state==PP::refused && r.p.bar.calls==1 && !r.p.ops && !r.p.pci.command);
        } else {
            assert(status.state==PP::isolated && r.p.bar.calls==151 && r.p.ops && r.transitions.size()==2);
        }
        assert(output.present==99 && !output.post.domain && !output.post.parkedNs);
        assert(task.run().state==PP::refused);
    }
    std::puts("GP106 cold copy: four mapping overlaps refused before output publication.");
}

// Supply the copy fixture's original objects to the programming model,
// rather than manufacturing a second GPU with the same registry IDs.
void prepareCold(ColdFixture &f) {
    auto &pci=f.pci;
    assert(!pci.command && !pci.client && f.domain.same(f.mapper));
    auto &bar=pci.bar;
    for (auto &page:bar.pages) {
        assert(!page.acquired || (page.unmapped && page.released));
        page={};
    }
    bar.calls=0;
    bar.routing=false;
    Buffer image=romFixture(0,512,true,true,1);
    image.resize(0x90000,0xff);
    const PowerHardware shared{pci,f.owner,f.mapper,f.epoch};
    {
        pci.driver=&f;
        pci.lifetime=[](void *ctx,unsigned action) {
            auto &s=*static_cast<ColdFixture *>(ctx);
            assert(!action && !s.opens++ && !s.pci.client && !s.pci.command);
            return true;
        };
        assert(pci.open(&f.owner));
        ColdRig r(image,&shared);
        r.p.lease.previous=51;
        auto *top=bar.pages[5].words+0x700/4;
        __builtin_memcpy(top,f.table.second.device,sizeof(f.table.second.device));
        if (f.incomplete) top[0]=0;
        if (f.during) {
            bar.postOwner=&f;
            bar.postEvent=[](void *v,unsigned i) {
                auto &input=*static_cast<ColdFixture *>(v);
                if (!i) input.during(input);
            };
        }
        f.owner.loop=&f.loop;
        Cold worker(r.p.device,r.p.lease,r.p.candidate,r.p.chip.grants,f.loop,r.p.gate,r.serial);
        fp::Survey survey{};
        auto rc=worker.run(survey,f.domain,&f.ticket);
        assert(rc.state==PP::completed && !pci.command && r.transitions.size()==4);
        if (!f.incomplete && !f.during) {
            Cold other(r.p.device,r.p.lease,r.p.candidate,r.p.chip.grants,f.loop,r.p.gate,r.serial);
            fp::Survey untouched{};
            assert(other.run(untouched,f.domain,&f.ticket).state==PP::refused);
            other.revoke();
            assert(f.ticket.live() && !untouched.post.domain && r.transitions.size()==4);
        }
        if (f.revokePower) {
            assert(f.ticket.live());
            worker.revoke();
            assert(!f.ticket.live() && !pci.command && r.transitions.size()==4);
        }
        if (f.incomplete)
            assert(survey.state==fp::Observation::UnknownTable && !survey.post.domain);
        else
            assert(survey.state==fp::Observation::Complete && survey.post.domain==&f.domain &&
                   survey.post.ordinal==53 && survey.post.posted==0x102 && survey.post.parkedNs);
        assert(bar.calls==(f.incomplete ? 150u : 151u));
        assert(!r.p.locked && pci.client==&f.owner);
        assert(f.opens==1);
        pci.lifetime=nullptr;
        pci.driver=nullptr;
        pci.decodeOwner=nullptr;
        pci.changeCommand=nullptr;
        bar.rom=nullptr;
        bar.postOwner=nullptr;
        bar.postEvent=nullptr;
    }
    assert(f.domain.same(f.mapper) && f.mapper.refs==1 && f.epoch==first.generation);
    // Keep the elapsed time when the next fixture changes the clock step.
    board_clock::origin+=board_clock::calls*board_clock::step;
    board_clock::calls=0;
}

static void checkColdCancellation() {
    Buffer image=romFixture(0,512,true,true,1);
    image.resize(0x90000,0xff);
    for (unsigned i=0;i<4;++i) {
        ColdRig r(image);
        IOService other;
        IOPCIDevice different;
        orchard::pascal::ColdTicket ticket(i==0 ? different : r.p.pci,i==1 ? other : r.p.owner);
        auto task=r.make();
        if (i==2) assert(!ticket.willChange(&r.p.pci));
        if (i==3) assert(!ticket.willChange(nullptr));
        assert(task.worker.run(task.output,r.domain,&ticket).state==PP::refused);
        assert(!ticket.active() && r.transitions.empty() && !r.p.bar.calls && !r.p.ops);
        ticket.revoke();
    }
    for (bool before:{true,false}) for (bool notification:{true,false}) {
        ColdRig r(image);
        orchard::pascal::ColdTicket ticket(r.p.pci,r.p.owner);
        auto task=r.make();
        if (before) {
            if (notification) assert(!ticket.willChange(&r.p.pci));
            else task.revoke();
            assert(task.worker.run(task.output,r.domain,&ticket).state==PP::refused);
            assert(r.transitions.empty() && !r.p.bar.calls && !r.p.ops);
        } else {
            pauseHandshake.store(1);
            std::thread retire([&] {
                while (pauseHandshake.load()==1) std::this_thread::yield();
                assert(pauseHandshake.load()==2 && ticket.live());
                if (notification) {
                    assert(ticket.active());
                    assert(ticket.willChange(&r.p.pci)==orchard::PowerDrain::waitUs);
                } else task.revoke();
                assert(!ticket.active());
                pauseHandshake.store(3);
            });
            const auto rc=task.worker.run(task.output,r.domain,&ticket);
            pauseHandshake.store(4);
            retire.join();
            assert(rc.state==PP::isolated && r.transitions.size()==2);
            assert(r.p.chip.starts==1 && !r.p.chip.clears && !r.p.locked);
        }
        assert(!ticket.active() && task.output.present==99 && !task.output.post.domain);
        if (notification) {
            assert(!ticket.willChange(&r.p.pci));
            ticket.revoke();
        }
        assert(!ticket.live());
    }
    std::puts("GP106 cold copy: four owner/power refusals, four cancellations including concurrent PPWR polling.");
}
