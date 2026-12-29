// SPDX-License-Identifier: MIT
static void routeTable(ColdRig &r) {
    auto &pages=r.p.bar.pages;
    auto *table=pages[5].words+0x700/4;
    table[3]|=8|(9u<<15);
    table[4]|=4|(6u<<3);
    for (unsigned i=0;i<2;++i)
        std::memcpy(pages[7+i].words,pages[4+i].words,sizeof(pages[4+i].words));
    auto *fifo=pages[9].words;
    fifo[1]=4;
    fifo[2]=4096;
    fifo[0x390/4+1]=8;
    fifo[0x390/4+3]=1;
}

static void verifyPostRoutes(const Buffer &image,unsigned writes) {
    using namespace orchard::pascal;
    const route::Assignment expected{{2,1,3,1},4096,{1u<<21,1u<<9,1u<<6}};
    const Words parked{0x400,0x402,0x400,0};
    unsigned firstMap=0,lastMap=0,middle=0;
#ifdef ORCHARD_NESTED_ROUTES
    unsigned withoutGrant=0,withGrant=0;
    {
        ColdRig r(image);
        routeTable(r);
        auto job=r.make();
        assert(job.run().state==PP::completed && !job.worker.candidates());
        assert(r.p.bar.calls==151 && !r.checks[3] && r.transitions==parked && r.p.ops==writes);
        withoutGrant=r.p.pci.searches;
        assert(withoutGrant==79);
    }
#endif
    for (unsigned mode=0;mode<7;++mode) {
        ColdRig r(image);
        routeTable(r);
        auto &pages=r.p.bar.pages;
        auto *fifo=pages[9].words;
        for (auto i:{5,8}) {
            auto *table=pages[i].words+0x700/4;
            if (mode==1) table[0]|=8|(9u<<15); // interrupt conflict
            if (mode==2) table[1]|=4|(6u<<3);  // fault conflict
            if (mode==3) table[3]^=(21u^12u)<<9; // reset conflict
        }
        if (mode==4) fifo[0x390/4+3]|=8; // multiple queues
        if (mode==5) fifo[0x390/4+1]|=1; // queue serves graphics too
        if (mode==6) {
            pages[4].words[0x204/4]=8;
            pages[7].words[0x204/4]=8;
        }
        auto job=r.make();
        auto &worker=job.worker;
        uint64_t fifoLease=r.p.epoch;
        assert(!worker.candidates());
        const auto done=worker.run(job.output,r.domain,&fifoLease);
        assert(done.state==PP::completed && done.transfer==di::Result::traceComplete);
        const auto *found=worker.candidates();
        assert(found && found->generation==fifoLease && found->ordinal==4 && found->present==4);
        assert(found->dedicated==((mode==4 || mode==5) ? 0u : 4u));
        assert(found->candidates==(mode ? 0u : 4u));
        for (unsigned i=0;i<route::copies;++i)
            assert(found->lanes[i]==(!mode && i==2 ? expected : route::Assignment{}));
        assert(r.p.bar.calls==154 && r.transitions==parked && !r.p.pci.command && r.p.ops==writes);
        for (const auto &page:pages) assert(page.unmapped && page.released);
        assert(job.run().state==PP::refused && r.p.bar.calls==154);
        if (!mode) {
            firstMap=r.checks[3];
            lastMap=r.checks[5];
#ifdef ORCHARD_NESTED_ROUTES
            withGrant=r.p.pci.searches;
            assert(withGrant>withoutGrant);
#endif
            assert(firstMap && lastMap>firstMap);
            middle=lastMap+(r.p.pci.checks-lastMap)/2;
            ++fifoLease;
            assert(worker.candidates()==found && found->generation!=fifoLease);
        }
    }
    for (unsigned mode=0;mode<4;++mode) {
        ColdRig r(image);
        if (mode==3) r.p.lease.previous=UINT64_MAX-3;
        auto job=r.make();
        uint64_t grant=r.p.epoch+(mode==0);
        const uint64_t *word=mode==1 ? &r.p.epoch : mode==2 ? &job.output.post.generation : &grant;
        assert(job.worker.run(job.output,r.domain,word).state==PP::refused);
        assert(!job.worker.candidates() && !r.p.bar.calls && !r.p.ops && r.transitions.empty());
    }
    unsigned blocked=0;
    auto reject=[&](ColdRig &r,uint64_t *word=nullptr) {
        uint64_t grant=r.p.epoch;
        auto task=r.make();
        r.pending=&task.worker;
        assert(task.worker.run(task.output,r.domain,word ? word : &grant).state==PP::isolated);
        assert(!task.worker.candidates() && task.output.present==99 && !task.output.post.generation);
        assert(task.run().state==PP::refused && r.p.ops==writes && r.transitions.size()>=2);
        for (const auto &page:r.p.bar.pages) assert(!page.acquired || (page.unmapped && page.released));
        ++blocked;
    };
    for (unsigned i=3;i<6;++i) for (unsigned event=1;event<=16;++event) {
        ColdRig r(image);
        routeTable(r);
        r.trigger=i;
        if (event<=12) r.event=event;
        else if (event==13) r.p.bar.fail=149+i;
        else if (event==14) r.p.bar.failedDrop=149+i;
        else if (event==15) r.p.bar.changed=149+i;
        else r.p.bar.pages[4+i].shift=4096;
        reject(r);
    }
    for (unsigned mode=0;mode<18;++mode) {
        ColdRig r(image);
        routeTable(r);
        auto &pages=r.p.bar.pages;
        auto *id=pages[7].words;
        auto *top=pages[8].words;
        auto *fifo=pages[9].words;
        switch (mode) {
        case 0: id[0]^=1; break;
        case 1: id[0x200/4]^=1; break;
        case 2: id[0x204/4]^=1; break;
        case 3: top[0x40c/4]^=4; break;
        case 4: top[0x700/4+4]^=8; break;
        case 5: fifo[1]=0; break;
        case 6: fifo[1]=5; break;
        case 7: fifo[1]=3; break;
        case 8: fifo[2]=4097; break;
        case 9: fifo[0x390/4+1]=0; break;
        case 10: pages[9].alias=reinterpret_cast<uintptr_t>(id); break;
        case 11: r.when=3; break;
        case 12: r.when=4; break;
        case 13: case 14: case 15: case 16:
            id[(mode<15 ? 0x100 : 0x140)/4+(mode-13)%2]=1; break;
        case 17: fifo[2]=127; break;
        }
        reject(r);
    }
    for (unsigned check:{firstMap+1,lastMap+1,lastMap+5}) {
        ColdRig r(image);
        routeTable(r);
        uint64_t grant=r.p.epoch;
        r.p.pci.changeAt=check;
        r.p.pci.changeEpoch=&grant;
        reject(r,&grant);
        assert(grant!=r.p.epoch);
    }
    // Each FIFO choice is valid alone: flipping bit zero adds another
    // runlist (also exercised as mode 5 above). Only the disagreement
    // between the two reads should make the entire observation fail.
    for (unsigned i:{0u,1u,2u}) {
        ColdRig r(image);
        routeTable(r);
        auto *word=r.p.bar.pages[9].words+0x390/4+i;
        const auto before=*word;
        auto &pci=r.p.pci;
        pci.changeAt=middle;
        pci.changeWord=word;
        reject(r);
        assert(*word==(before^1));
    }
    assert(blocked==72);
    std::printf("GP106 route survey: one candidate, six exclusions, four refusals, %u interruptions. No bus lead. Host only.\n",blocked);
#ifdef ORCHARD_NESTED_ROUTES
    // The unleased inventory ends in two PCI transitions (four power
    // checks). Fail every extra search, then each side of both edges.
    for (unsigned n=withoutGrant-3;n<=withGrant;++n) {
        ColdRig r(image);
        routeTable(r);
        r.p.pci.badSearch=n;
        reject(r);
        const unsigned count=n<=withGrant-4 ? 2 : (n+8-withGrant)/2;
        assert(r.transitions==Words(parked.begin(),parked.begin()+count));
        assert(r.p.pci.searches==n && !r.p.locked);
    }
    assert(blocked==72+withGrant-withoutGrant+4);
    std::printf("Nested routes: %u additional power checks and 4 park checks. No stale candidate.\n",
                withGrant-withoutGrant);
#endif
}
