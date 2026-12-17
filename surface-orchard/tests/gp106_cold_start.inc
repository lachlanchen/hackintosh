// SPDX-License-Identifier: MIT
#include "gp106_cold_fixture.hpp"

static void checkColdAliases() {
    Buffer image=fixture(0,512,true,true,1);
    image.resize(0x90000,0xff);
    for (bool early:{true,false}) for (bool record:{true,false}) {
        alignas(4096) orchard::pascal::ColdTicket ticket;
        alignas(4096) fp::Survey output{};
        output.present=99;
        ColdRig r(image);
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
    Buffer image=fixture(0,512,true,true,1);
    image.resize(0x90000,0xff);
    const PowerHardware shared{pci,f.owner,f.mapper,f.epoch};
    {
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
        auto worker=r.make();
        auto rc=worker.worker.run(worker.output,f.domain,&f.ticket);
        assert(rc.state==PP::completed && !pci.command && r.transitions.size()==4);
        const auto &survey=worker.output;
        if (f.incomplete)
            assert(survey.state==fp::Observation::UnknownTable && !survey.post.domain);
        else
            assert(survey.state==fp::Observation::Complete && survey.post.domain==&f.domain &&
                   survey.post.ordinal==53 && survey.post.posted==0x102 && survey.post.parkedNs);
        assert(bar.calls==(f.incomplete ? 150u : 151u));
        assert(!r.p.locked && pci.client==&f.owner);
        pci.client=nullptr;
        pci.decodeOwner=nullptr;
        pci.changeCommand=nullptr;
        f.owner.loop=nullptr;
        bar.rom=nullptr;
        bar.postOwner=nullptr;
        bar.postEvent=nullptr;
    }
    assert(f.domain.same(f.mapper) && f.mapper.refs==1 && f.epoch==first.generation);
    // Keep the elapsed time when the next fixture changes the clock step.
    board_clock::origin+=board_clock::calls*board_clock::step;
    board_clock::calls=0;
}
