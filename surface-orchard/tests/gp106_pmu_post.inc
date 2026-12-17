// SPDX-License-Identifier: MIT
// All three pages are new after PPWR teardown. They are never writable.
void ColdRig::setupPost() {
    p.owner.entry=21;
    p.pci.entry=22;
    assert(domain.acquire(p.mapper));
    auto &bar=p.bar;
    auto id=bar.pages[4].words;
    auto table=bar.pages[5].words+0x700/4;
    id[0]=0x136000a1;
    id[0x200/4]=0x2030112c;
    id[0x204/4]=10;
    bar.pages[5].words[0x40c/4]=0x102;
    table[0]=0x80000036|(12u<<9); table[1]=0x80104001; table[2]=3;
    table[3]=0x84600036|(21u<<9); table[4]=0x88104001; table[5]=0x4f;
    bar.pages[6].words[0xce0/4]=0x307;
    bar.postOwner=this;
    bar.postEvent=[](void *opaque,unsigned i) {
        auto &r=*static_cast<ColdRig *>(opaque);
        auto &p=r.p;
        assert(r.transitions.size()==2 && p.pci.command==0x402 && !p.locked);
        assert(p.chip.scratch==2 && !p.chip.interrupts && !p.chip.grants.nonstall);
        r.checks[i]=p.pci.checks;
        if (i!=r.trigger) return;
        switch (r.event) {
        case 0: break;
        case 1: ++p.epoch; break;
        case 2: board_clock::origin+=8000000000ULL; break;
        case 3: board_clock::back=board_clock::calls+1; break;
        case 4: p.pci.capabilities[0x6a/2]|=1; break;
        case 5: p.pci.command|=4; break;
        case 6: r.pending->revoke(); break;
        case 7: p.bar.shift=4096; break;
        case 8: p.pci.parent=nullptr; break;
        case 9: r.domain.retire(); break;
        case 10: ++p.owner.entry; break;
        case 11: ++p.pci.entry; break;
        case 12: ++p.mapper.entry; break;
        default: std::abort();
        }
    };
}

static void verifyPost(const Buffer &image,unsigned writes) {
    // A missing or stale binding must fail before the first PCI write.
    for (unsigned i=0;i<5;++i) {
        ColdRig r(image);
        auto task=r.make();
        switch (i) {
        case 0: r.domain.retire(); break;
        case 1: ++r.p.mapper.entry; break;
        case 2: r.p.owner.entry=0; break;
        case 3: r.p.pci.entry=0; break;
        case 4: r.p.pci.entry=r.p.owner.entry; break;
        }
        assert(task.run().state==PP::refused && task.run().state==PP::refused);
        assert(r.transitions.empty() && !r.p.ops && !r.p.bar.calls && !r.p.pci.command);
        assert(task.output.present==99 && !task.output.post.domain && !task.output.post.parkedNs);
    }
    unsigned isolated=0;
    const auto reject=[&](ColdRig &r) {
        auto task=r.make();
        r.pending=&task.worker;
        const auto status=task.run();
        if (status.state!=PP::isolated) {
            std::fprintf(stderr,"Post case %u: %u maps, %zu transitions, status %u\n",
                         isolated,r.p.bar.calls,r.transitions.size(),unsigned(status.state));
            std::abort();
        }
        assert(task.output.state==fp::Observation::None && task.output.present==99 &&
               task.output.unshared==98 && !task.output.size.first.generation && !task.output.paths);
        assert(!task.output.post.domain && !task.output.post.parkedNs);
        assert(task.run().state==PP::refused && r.transitions.size()==2 && r.p.ops==writes);
        for (const auto &page:r.p.bar.pages) assert(!page.acquired || (page.released && page.unmapped));
        ++isolated;
    };
    for (unsigned i=0;i<3;++i) {
        for (unsigned kind=1;kind<=12;++kind) {
            ColdRig r(image);
            r.event=kind;
            r.trigger=i;
            reject(r);
        }
        for (unsigned kind=0;kind<7;++kind) {
            ColdRig r(image);
            auto &b=r.p.bar;
            auto &m=b.pages[4+i];
            switch (kind) {
            case 0: b.fail=149+i; break;
            case 1: b.changed=149+i; break;
            case 2: b.failedDrop=149+i; break;
            case 3: m.shift=4096; break;
            case 4: m.bytes=4095; break;
            case 5: m.extent=4095; break;
            case 6: m.alias=reinterpret_cast<uintptr_t>(b.pages[4].words)+1; break;
            }
            reject(r);
        }
    }
    for (unsigned i=0;i<13;++i) {
        ColdRig r(image);
        auto &pages=r.p.bar.pages;
        switch (i) {
        case 0: pages[4].words[0]^=1; break;
        case 1: pages[5].words[0x40c/4]^=2; break;
        case 2: pages[5].words[0x40c/4]^=4; break;
        case 3: pages[5].words[0x700/4+63]=UINT32_MAX; break;
        case 4: pages[4].words[0x200/4]=UINT32_MAX; break;
        case 5: pages[4].words[0x204/4]=16; break;
        case 6: pages[6].words[0xce0/4]=0x207; break;
        case 7: pages[5].alias=reinterpret_cast<uintptr_t>(pages[4].words); break;
        case 8: pages[6].alias=reinterpret_cast<uintptr_t>(pages[5].words); break;
        case 9: pages[4].words[0x100/4]=1; break;
        case 10: pages[4].words[0x104/4]=1; break;
        case 11: pages[4].words[0x140/4]=1; break;
        case 12: pages[4].words[0x144/4]=1; break;
        }
        reject(r);
        if (i!=6 && i!=8) assert(r.p.bar.calls<=150);
    }
    unsigned checks[3]{};
    for (unsigned i=0;i<3;++i) {
        ColdRig r(image);
        auto &b=r.p.bar;
        if (!i) b.pages[6].words[0xce0/4]|=0x40000000u;
        if (i==1) b.pages[4].words[0x200/4]&=~ORCHARD_PATH_MEMORY;
        if (i==2) b.pages[5].words[0x700/4]=0;
        auto task=r.make();
        assert(task.run().state==PP::completed && r.transitions.size()==4 && !r.p.pci.command);
        assert(r.p.ops==writes);
        const auto &s=task.output;
        if (i) {
            assert(b.calls==150 && s.state==fp::Observation::UnknownTable);
            assert(!s.present && !s.unshared && !s.size.first.generation);
            assert(!s.post.domain && !s.post.parkedNs && !s.post.generation);
        } else {
            fp::Capacity cap{};
            assert(b.calls==151 && s.state==fp::Observation::Complete);
            assert(fp::capacity(s.size.first,s.size.second,cap));
            assert(cap.nominal==(6ULL<<30) && cap.addressable==cap.nominal/16*15);
            std::memcpy(checks,r.checks,sizeof(checks));
        }
    }
    assert(checks[0] && checks[1]>checks[0] && checks[2]>checks[1]+16);
    // Change a previously read word between the first and last snapshots.
    for (unsigned i=0;i<5;++i) {
        ColdRig r(image);
        auto &p=r.p.pci;
        auto &pages=p.bar.pages;
        p.changeAt=checks[1]+17;
        switch (i) {
        case 0: p.changeWord=pages[4].words+0x200/4; break;
        case 1: p.changeWord=pages[4].words+0x204/4; break;
        case 2: p.changeWord=pages[5].words+0x40c/4; break;
        case 3: p.changeWord=pages[5].words+0x700/4; break;
        case 4: p.changeWord=pages[6].words+0xce0/4; p.changeAt=checks[2]+5; break;
        }
        reject(r);
        assert(p.checks>=p.changeAt);
    }
    assert(isolated==75);
    std::printf("PPWR inventory: 75 isolated changes, reduced PFB, two incomplete surveys. No DMA.\n");
}
