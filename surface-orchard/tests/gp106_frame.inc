// SPDX-License-Identifier: MIT
// Included by the FECS harness only. No register reads or device allocations.
#include "../gpu/gp106/FirstSpace.hpp"

#ifdef ORCHARD_GR_ORACLE
extern "C" void reference_first(uint64_t,uint64_t,uint64_t,const uint64_t *,const uint64_t *,
                                const unsigned *,unsigned,uint8_t *,uint8_t *);
#endif

static void firstMapping(const fb::initial::Input &request,const fb::Placement &plan,
                         unsigned context,fb::initial::Mirror &mirror,bool faults) {
    Workspace w{};
    assert(workspace(request.channel.routing->image.topology,context,w));
    const auto &s=plan.storage;
    const unsigned scratchPages=unsigned((reserved+context+page-1)/page);
    const unsigned workingPages=unsigned((w.buffers.patch.va-w.buffers.pagePool.va)/page);
    assert(s.scratch.bytes==scratchPages*page);
    assert(plan.temporary.bytes==(6+(scratchPages+511)/512+(workingPages+511)/512)*page);
    std::memset(&mirror,0xff,sizeof(mirror));
    assert(fb::initial::encode(request,mirror) && fb::initial::inspect(request,mirror));
#ifdef ORCHARD_GR_ORACLE
    static fb::initial::Mirror expected;
    std::memset(&expected,0,sizeof(expected));
    const uint64_t va[]={s.scratchVA,w.buffers.pagePool.va};
    const uint64_t fbOffsets[]={s.scratch.offset,plan.workspace.offset+w.tables*page};
    const unsigned pages[]={scratchPages,workingPages};
    reference_first(plan.temporary.offset,s.scratchVA+reserved,vaLimit,va,fbOffsets,pages,
                    unsigned(plan.temporary.bytes/page),expected.instance,expected.tables);
    assert(!std::memcmp(&mirror,&expected,sizeof(expected)));
#endif
    if (!faults) return;
    auto corrupt=[&](uint8_t &p) {
        for (unsigned bit=0;bit<8;++bit) {
            p^=1u<<bit;
            assert(!fb::initial::inspect(request,mirror));
            p^=1u<<bit;
        }
    };
    for (unsigned i=0x200;i<0x218;++i) corrupt(mirror.instance[i]);
    corrupt(mirror.instance[0]);
    corrupt(mirror.instance[page-1]);
    for (unsigned i=0;i<plan.temporary.bytes;i+=page) {
        corrupt(mirror.tables[i]);
        corrupt(mirror.tables[i+page-1]);
    }
    corrupt(mirror.tables[3*page+8]);
    corrupt(mirror.tables[5*page+8]);
    corrupt(mirror.tables[6*page+(scratchPages-1)*8]);
    corrupt(mirror.tables[6*page+scratchPages*8]);
    corrupt(mirror.tables[7*page+(workingPages-1)*8]);
    corrupt(mirror.tables[7*page+workingPages*8]);
    corrupt(mirror.tables[sizeof(mirror.tables)-1]);
    static fb::initial::Mirror unchanged;
    unchanged=mirror;
    for (unsigned i=0;i<13;++i) {
        auto channel=request.channel;
        fb::initial::Input bad{request.arena,request.grant,channel,request.binding};
        switch (i) {
        case 0: ++bad.grant.generation; break;
        case 1: ++bad.grant.ticket; break;
        case 2: ++bad.binding.instance; break;
        case 3: bad.binding.pointer^=4; break;
        case 4: bad.binding.pointer+=page; break;
        case 5: channel.routing=nullptr; break;
        case 6: ++channel.slots.channel; break;
        case 7: ++channel.generation; break;
        case 8: channel.reservation.offset+=page; break;
        case 9: channel.reservation.bytes+=page; break;
        case 10: channel.golden.data=mirror.tables; break;
        case 11: channel.golden.bytes=context; break;
        case 12: channel.golden.discoveredBytes=context; break;
        }
        assert(!fb::initial::inspect(bad,mirror) && !fb::initial::encode(bad,mirror));
        assert(!std::memcmp(&mirror,&unchanged,sizeof(mirror)));
    }
    assert(fb::initial::inspect(request,mirror));
    std::puts("GP106 first mapping: VRAM root, private scratch and GR buffers, no queue. Synthetic only.");
}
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
    const auto needed=plan.temporary.offset+plan.temporary.bytes-grant.extent.offset;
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
        if (i==14) assert(out.temporary.offset+out.temporary.bytes==g.extent.offset+needed);
        else assert(!out.workspace.offset && !out.banks.shadowStart && !out.userd);
        assert(!test.place(grant,route,sizes,out) && !test.begin(a,b,grant,banks));
    }
    std::puts("GP106 frame: 2048 size encodings, protected bounds, ticket continuity and exact fit. Synthetic only.");
}

static Input frameBridge(fb::Arena &arena,Input input,Bytes scratch,Bytes copy,bool faults,
                         const fb::Reading &samples,fb::Grant &issued) {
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
    assert(plan.temporary.offset==plan.workspace.offset+plan.workspace.bytes);
    assert(plan.temporary.bytes>=8*page && plan.temporary.bytes<=31*page);
    if (faults) frameBounds(first,second,grant,*input.routing,sizes,plan);

    Binding binding{};
    assert(session.prepare(now,plan.storage,binding));
    input.golden={};
    input.slots=slot;
    input.reservation=plan.workspace;
    const fb::initial::Input request{arena,grant,input,binding};
    static fb::initial::Mirror mirror;
    firstMapping(request,plan,sizes.context,mirror,faults);
    send(session,5);
    assert(session.observe(now,5,0x11) && session.generated(now,binding));
    send(session,6);
    assert(session.observe(now,6,0x11));
    assert(!arena.contains(grant,input) && session.finish(now,0,scratch,copy,input));
    assert(!fb::initial::inspect(request,mirror));
    assert(arena.contains(grant,input));
    auto stale=grant;
    ++stale.ticket;
    auto other=input;
    other.slots.userdPoolVram+=page;
    assert(!arena.contains(stale,input) && !arena.contains(grant,other));
    other=input;
    other.reservation.bytes+=page;
    assert(!arena.contains(grant,other));
    issued=grant;
    return input;
}
