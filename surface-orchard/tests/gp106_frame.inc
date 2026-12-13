// SPDX-License-Identifier: MIT
// Included by the FECS harness only. No register reads or device allocations.
static void frameBounds(fb::Sample a,fb::Sample b,fb::Grant grant,
                        const Routing &route,Sizes sizes,fb::Placement plan) {
    constexpr uint64_t limit=6ULL<<30, head=1<<18, tail=1<<20;
    unsigned decoded=0;
    for (unsigned word=0;word<1024;++word) for (unsigned reduced : {0u,0x40000000u}) {
        auto first=a,second=b;
        first.sizeWord=second.sizeWord=word|reduced;
        fb::Capacity c{1,2,{3,4}};
        const bool known=word==0x307 || word==0x188 || word==0xc9 || word==0x6a || word==0x3b;
        assert(fb::capacity(first,second,c)==known);
        if (known) {
            ++decoded;
            const auto last=reduced ? limit-(limit>>4) : limit;
            assert(c.nominal==limit && c.addressable==last && c.interior.offset==head);
            assert(c.interior.bytes+head+tail==last);
        } else assert(c.nominal==1 && c.addressable==2 && c.interior.offset==3 && c.interior.bytes==4);
    }
    assert(decoded==10);
    auto refuse=[](fb::Sample x,fb::Sample y,fb::Grant g) {
        fb::Arena test;
        orchard::firmware::BankPlacement banks{1,2,3};
        assert(!test.begin(x,y,g,banks));
        assert(banks.shadowStart==1 && banks.allocationBytes==2 && banks.memoryLimit==3);
    };
    for (unsigned i=0;i<32;++i) {
        auto second=b;
        second.sizeWord^=1u<<i;
        refuse(a,second,grant);
        second=b;
        second.boot0^=1u<<i;
        refuse(a,second,grant);
    }
    for (unsigned i=0;i<20;++i) {
        auto first=a,second=b;
        auto g=grant;
        switch (i) {
        case 0: first.ordinal=0; break;
        case 1: first.ordinal=second.ordinal; break;
        case 2: ++second.generation; break;
        case 3: g.ticket=0; break;
        case 4: ++g.generation; break;
        case 5: g.extent.offset=head-page; break;
        case 6: g.extent.offset=limit-tail; break;
        case 7: g.extent={head,limit-tail-head+page}; break;
        case 8: g.extent.bytes=~uint64_t(page-1); break;
        case 9: ++g.extent.offset; break;
        case 10: g.extent.bytes=2*head-page; break;
        case 11: g.channels=4097; break;
        case 12: g.channel=g.channels; break;
        case 13: g.group=g.channels; break;
        case 14: g.runQueue=2; break;
        case 15: g.extent.offset=~uint64_t(page-1); break;
        case 16: first.sizeWord=second.sizeWord=0x10000307; break;
        case 17: ++second.ordinal; break;
        case 18: first.ordinal=~uint64_t(0)-1; second.ordinal=~uint64_t(0); break;
        case 19: first.ordinal=~uint64_t(0); second.ordinal=0; break;
        }
        refuse(first,second,g);
    }
    const auto needed=plan.workspace.offset+plan.workspace.bytes-grant.extent.offset;
    for (unsigned i=0;i<17;++i) {
        fb::Arena test;
        auto g=grant;
        auto query=sizes;
        auto input=route;
        g.extent.bytes=i ? needed : needed-page;
        orchard::firmware::BankPlacement banks{};
        assert(test.begin(a,b,g,banks));
        switch (i) {
        case 1: ++g.generation; break;
        case 2: ++g.ticket; break;
        case 3: g.extent.bytes+=page; break;
        case 4: g.extent.offset+=page; break;
        case 5: ++g.channels; break;
        case 6: ++g.channel; break;
        case 7: ++g.group; break;
        case 8: g.runQueue^=1; break;
        case 9: query.zcull=0; break;
        case 10: query.context=UINT32_MAX; break;
        case 11: ++query.perfmon; break;
        case 12: ++input.first.generation; break;
        case 13: ++input.image.ordinal; break;
        case 15:
        case 16:
            input.first.ordinal=i==15 ? a.ordinal : b.ordinal;
            input.second.ordinal=input.first.ordinal+1;
            assert(distribution(input.first,input.second,input.image));
            break;
        }
        fb::Placement out{};
        assert(test.place(g,input,query,out)==(i==14));
        if (i==14) assert(out.workspace.offset+out.workspace.bytes==g.extent.offset+needed);
        else assert(!out.workspace.offset && !out.banks.shadowStart && !out.userd);
        assert(!test.place(grant,route,sizes,out) && !test.begin(a,b,grant,banks));
    }
    std::puts("GP106 frame: 2048 size encodings, protected bounds, ticket continuity and exact fit. Synthetic only.");
}

static Input frameBridge(fb::Arena &arena,Input input,Bytes scratch,Bytes copy,bool faults,
                         const fb::Reading &samples) {
    const bool upper=input.slots.instanceVram>=(1ULL<<32);
    const auto &first=samples.first,&second=samples.second;
    const uint64_t begin=upper ? (1ULL<<32)-0x40000 : 0x41000;
    const fb::Grant grant{now.generation,7,{begin,128ULL<<20},4096,47,7,1};
    orchard::firmware::BankPlacement banks{};
    assert(arena.begin(first,second,grant,banks));
    assert(banks.shadowStart==(upper ? begin : 0x80000) && banks.allocationBytes==0x80000);
    Session session;
    sized(session,unsigned(copy.size),nullptr,banks);
    Sizes sizes{};
    fb::Placement plan{};
    assert(session.sizes(sizes) && arena.place(grant,*input.routing,sizes,plan));
    const auto &slot=plan.storage.slots;
    assert(slot.instanceVram==banks.shadowStart+0x80000 && slot.userdPoolVram==slot.instanceVram+page);
    assert(plan.userd==slot.userdPoolVram+512*47 && plan.runlist.offset==slot.userdPoolVram+(2<<20));
    assert(plan.runlist.bytes==page && plan.storage.scratch.offset==plan.runlist.offset+page);
    assert(plan.workspace.offset==plan.storage.scratch.offset+plan.storage.scratch.bytes);
    assert(plan.workspace.bytes==input.reservation.bytes);
    if (faults) frameBounds(first,second,grant,*input.routing,sizes,plan);

    Binding binding{};
    assert(session.prepare(now,plan.storage,binding));
    send(session,5);
    assert(session.observe(now,5,0x11) && session.generated(now,binding));
    send(session,6);
    assert(session.observe(now,6,0x11));
    input.golden={};
    input.slots=slot;
    input.reservation=plan.workspace;
    assert(!arena.contains(grant,input) && session.finish(now,0,scratch,copy,input));
    assert(arena.contains(grant,input));
    auto stale=grant;
    ++stale.ticket;
    auto other=input;
    other.slots.userdPoolVram+=page;
    assert(!arena.contains(stale,input) && !arena.contains(grant,other));
    other=input;
    other.reservation.bytes+=page;
    assert(!arena.contains(grant,other));
    return input;
}
