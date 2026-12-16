// SPDX-License-Identifier: MIT
// Included by the SEC2 controller test only.
#include "../gpu/gp106/AcrSpace.hpp"
#include <vector>

namespace boot=orchard::pascal::frame::acr;
namespace fb=orchard::pascal::frame;
namespace chan=orchard::pascal::channel;
namespace graph=orchard::pascal::gr;
using orchard::pascal::page;
using orchard::pascal::vaLimit;

#ifdef ORCHARD_GR_ORACLE
extern "C" void reference_acr(uint64_t,uint64_t,uint64_t,uint64_t,const uint64_t *,
                              uint8_t *,uint8_t *);
#endif

namespace {
constexpr uint64_t high=uint64_t(1)<<32, top=uint64_t(1)<<47;
constexpr boot::Backing pins{25,43,7,{page,high,high-page,top-page,high+page},2*page};
constexpr fb::Grant grant{25,12,{high-0x40000,64*1024*1024},128,1,3,0};
constexpr fb::Sample firstSize{25,1,0x136000a1,0x307},secondSize{25,2,0x136000a1,0x307};
static boot::Mirror staged,firstView,secondView;

static void encode(boot::Space &space,Board &card,boot::Layout &plan,
                   fb::Grant g=grant,boot::Backing backing=pins,bool reduced=false) {
    auto a=firstSize,b=secondSize;
    if (reduced) a.sizeWord=b.sizeWord=0x40000307;
    assert(space.prepare(a,b,g,backing,plan,staged));
    assert(plan.instance.offset+sizeof(staged)==g.extent.offset+g.extent.bytes &&
           plan.instance.bytes==page && plan.tables.offset==plan.instance.offset+page &&
           plan.tables.bytes==sizeof(staged.tables) &&
           plan.banks.shadowStart+plan.banks.allocationBytes<=plan.instance.offset);
    assert(space.inspect(backing,staged) && !space.channelArena() && !space.complete());
#ifdef ORCHARD_GR_ORACLE
    static boot::Mirror reference;
    std::memset(&reference,0,sizeof(reference));
    uint64_t pages[6];
    std::memcpy(pages,backing.load,sizeof(backing.load));
    pages[5]=backing.unload;
    reference_acr(plan.tables.offset,vaLimit,plan.images.loadVA,plan.images.unloadVA,
                  pages,reference.instance,reference.tables);
    assert(!std::memcmp(&reference,&staged,sizeof(staged)));
#endif
    card.lease.bank=plan.banks;
    card.lease.start=uint32_t((plan.banks.shadowStart+0x40000)>>8)|2;
    card.lease.limit=uint32_t((plan.banks.shadowStart+0x60000)>>8)|3;
    firstView=secondView=staged;
}

static void queue(boot::Space &space,Board &card) {
    assert(space.confirm(pins,firstView,pins,secondView) && space.start(pins,card.lease));
    card.immediate=true;
    for (unsigned i=0;i<5;++i) assert(!space.complete() && space.step(pins));
    assert(space.complete() && card.commands==2 && card.acks==3);
}

static graph::fecs::Session *sized(boot::Space &space,Board &card,unsigned context) {
    queue(space,card);
    auto *s=space.handoff(pins,0);
    assert(s && s->observe(card.now,0,1));
    for (unsigned i=1;i<=4;++i) {
        graph::fecs::Request r{};
        assert(s->request(r) && r.ordinal==i && s->published(card.now,r,0));
        if (i>1) assert(s->observe(card.now,i,i==2 ? context : page));
    }
    assert(s->state()==graph::fecs::Session::State::sized);
    return s;
}

static chan::Mappings mappings() {
    chan::Mappings m{};
    m.fifoIOVA=3*page;
    for (unsigned i=0;i<orchard::pascal::vm::pages;++i) m.training[i]=(4+i)*page;
    return m;
}

static graph::Routing routing() {
    graph::Routing r{};
    r.first={25,4,0x136000a1,5,{{0x409604,1},{0x502608,1},
             {0x500c30,1},{0x500c34,0},{0x500c38,0}}};
    r.second=r.first;
    ++r.second.ordinal;
    assert(graph::distribution(r.first,r.second,r.image));
    return r;
}

static void bridge(bool reduced,unsigned context) {
    Board card(emem,36,40,true);
    boot::Space space(card);
    boot::Layout plan{};
    encode(space,card,plan,grant,pins,reduced);
    auto *s=sized(space,card,context);
    fb::Grant usable{};
    fb::Placement assigned{};
    const auto maps=mappings();
    const auto route=routing();
    assert(space.place(pins,route,maps,usable,assigned));
    assert(usable.extent.offset==grant.extent.offset &&
           usable.extent.bytes==grant.extent.bytes-sizeof(boot::Mirror));
    assert(assigned.temporary.offset+assigned.temporary.bytes<=plan.instance.offset);
    graph::fecs::Binding binding{};
    assert(space.channelArena() && s->prepare(card.now,assigned.storage,binding));
    graph::Input in{&route,25,assigned.storage.slots,maps,1,assigned.workspace,{}};
    graph::Workspace workspace{};
    fb::Placement checked{};
    assert(!space.channelArena()->contains(usable,in));
    assert(space.channelArena()->initial(usable,in,binding,checked,workspace));
    assert(!space.channelArena()->initial(grant,in,binding,checked,workspace));
    for (unsigned i=5;i<=6;++i) {
        graph::fecs::Request r{};
        assert(s->request(r) && r.ordinal==i && s->published(card.now,r,0));
        assert(s->observe(card.now,i,i==5 ? 0x10 : 1));
        if (i==5) assert(s->generated(card.now,binding));
    }
    std::vector<uint8_t> scratch(graph::fecs::reserved+context),copy(context);
    for (unsigned i=0;i<context;++i) scratch[graph::fecs::reserved+i]=copy[i]=uint8_t(i*57);
    assert(s->finish(card.now,0,{scratch.data(),scratch.size()},{copy.data(),copy.size()},in));
    assert(space.channelArena()->contains(usable,in));
    assert(!space.channelArena()->contains(grant,in));
    for (unsigned i=0;i<14;++i) {
        auto other=in;
        auto &dma=i==13 ? other.maps.fifoIOVA : other.maps.training[i];
        dma=top-4*page;
        assert(!space.channelArena()->contains(usable,other));
        dma=pins.unload;
        assert(!space.channelArena()->contains(usable,other));
    }
    space.cancel();
    assert(!space.channelArena() && s->state()==graph::fecs::Session::State::failed);
}

static void negatives() {
    for (unsigned i=0;i<18;++i) {
        Board card(0,36,40);
        boot::Space space(card);
        boot::Layout plan{};
        fb::Grant g=grant;
        auto b=pins;
        switch (i) {
        case 0: ++b.generation; break;
        case 1: b.domain=0; break;
        case 2: b.ticket=0; break;
        case 3: b.load[1]=b.load[4]; break;
        case 4: b.load[1]=b.unload; break;
        case 5: b.load[2]=0; break;
        case 6: b.load[4]=top; break;
        case 7: ++b.unload; break;
        case 8: b.unload=top; break;
        case 9: g.ticket=0; break;
        case 10: g.extent.bytes=0x80000+5*page; break;
        case 11: g.extent.bytes=sizeof(staged); break;
        case 12: g.extent.bytes=UINT64_MAX; break;
        case 13: g.extent.offset=UINT64_MAX-4095; break;
        case 14: ++g.extent.bytes; break;
        case 15: g.extent.offset=page; break;
        case 16: g.extent.offset=(6ULL<<30)-0x100000-g.extent.bytes+page; break;
        case 17: ++b.load[3]; break;
        }
        plan.banks.memoryLimit=0x99;
        std::memset(&staged,0xa5,sizeof(staged));
        firstView=staged;
        assert(!space.prepare(firstSize,secondSize,g,b,plan,staged));
        assert(plan.banks.memoryLimit==0x99 && !std::memcmp(&firstView,&staged,sizeof(staged)));
        assert(!space.prepare(firstSize,secondSize,grant,pins,plan,staged));
        assert(!space.channelArena() && !card.operations);
    }
    for (unsigned i=0;i<18;++i) {
        Board card(0,36,40);
        boot::Space space(card);
        boot::Layout plan{};
        encode(space,card,plan);
        auto b=pins;
        if (i<8) {
            switch (i) {
            case 0: ++b.generation; break;
            case 1: ++b.ticket; break;
            case 2: ++b.domain; break;
            case 3: b.unload=3*page; break;
            case 4: b.load[0]=3*page; break;
            case 5: secondView.instance[0x201]^=1; break;
            case 6: firstView.tables[0]^=2; break;
            case 7: secondView.tables[5*page-1]=1; break;
            }
            assert(!space.confirm(pins,firstView,b,secondView));
        } else if (i==8) assert(!space.confirm(pins,firstView,pins,firstView));
        else if (i==9) assert(!space.confirm(pins,staged,pins,secondView));
        else if (i==10) assert(!space.start(pins,card.lease));
        else {
            assert(space.confirm(pins,firstView,pins,secondView));
            switch (i) {
            case 11: ++card.lease.bank.memoryLimit; break;
            case 12: card.lease.bank.shadowStart+=0x40000; break;
            case 13: ++card.lease.authenticatedAt.generation; break;
            case 14: ++card.lease.ticket; break;
            case 15: ++b.domain; break;
            case 16: ++b.unload; break;
            case 17: assert(space.start(pins,card.lease)); break;
            }
            assert(!space.start(b,card.lease));
        }
        assert(!space.step(pins) && !card.operations && !space.channelArena());
    }
    for (unsigned i=0;i<6;++i) {
        Board card(0,36,40);
        boot::Space space(card);
        boot::Layout plan{};
        encode(space,card,plan);
        card.immediate=true;
        assert(space.confirm(pins,firstView,pins,secondView) && space.start(pins,card.lease));
        for (unsigned j=0;j<i;++j) assert(space.step(pins));
        const auto ops=card.operations;
        auto b=pins;
        ++b.domain;
        if (i==5) assert(!space.handoff(b,0));
        else assert(!space.step(b));
        assert(!space.step(pins) && !space.complete() && !space.channelArena() && ops==card.operations);
    }
    const auto route=routing();
    for (unsigned i=0;i<6*14+2;++i) {
        Board card(0,36,40);
        boot::Space space(card);
        boot::Layout plan{};
        auto g=grant;
        if (i==85) g.extent.bytes=0x80000+sizeof(staged);
        encode(space,card,plan,g);
        auto *s=sized(space,card,page);
        auto m=mappings();
        if (i<84) {
            auto &entry=i%14==13 ? m.fifoIOVA : m.training[i%14];
            entry=i/14==5 ? pins.unload : pins.load[i/14];
        } else if (i==84) m.fifoIOVA=m.training[0];
        fb::Grant usable{};
        fb::Placement assigned{};
        assert(!space.place(pins,route,m,usable,assigned));
        assert(!space.channelArena() && s->state()==graph::fecs::Session::State::failed);
        assert(!usable.ticket && !assigned.temporary.bytes);
    }
}

static void acrTests() {
    static_assert(orchard::pascal::vm::pages==13);
    for (bool reduced : {false,true}) {
        for (unsigned i=0;i<128;++i) {
            Board card(emem,0,40);
            boot::Space space(card);
            boot::Layout plan{};
            auto g=grant;
            g.extent.offset=(i<64 ? high-32*page : 0x40000)+(i%64)*page;
            auto b=pins;
            for (unsigned j=0;j<5;++j) {
                if (j==3) b.load[j]-=uint64_t(i)*8*page;
                else b.load[j]+=uint64_t(i)*8*page;
            }
            encode(space,card,plan,g,b,reduced);
            assert(space.confirm(b,firstView,b,secondView));
        }
        for (unsigned n : {page,page+4,graph::maxContext}) bridge(reduced,n);
    }
    Board card(emem,0,40);
    boot::Space space(card);
    boot::Layout plan{};
    encode(space,card,plan);
    auto *data=reinterpret_cast<uint8_t *>(&firstView);
    for (unsigned i=0;i<sizeof(firstView);i+=8) {
        data[i]^=1;
        assert(!space.inspect(pins,firstView));
        data[i]^=1;
    }
    negatives();
    std::puts("ACR: 256 layouts, 3072 descriptor mutations, 128 refusals and six FECS placements. Host only.");
}
}
