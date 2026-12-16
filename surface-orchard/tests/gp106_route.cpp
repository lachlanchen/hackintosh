// SPDX-License-Identifier: MIT
#include "../gpu/gp106/EngineRoute.hpp"
#include <cassert>
#include <cstdio>
#include <initializer_list>

using namespace orchard::pascal;
using namespace orchard::pascal::route;

#ifdef ORCHARD_ROUTE_ORACLE
extern "C" uint32_t enable_reference(const uint32_t *,unsigned);
extern "C" bool route_reference(const uint32_t *,const uint32_t *,uint32_t,uint32_t,
                                 unsigned,unsigned,unsigned,unsigned,uint32_t);
#endif

static uint32_t owner(unsigned id,unsigned list) { return 0x80000032u|(id<<26)|(list<<21); }
static uint32_t instance(unsigned n) { return 0x80104001u|(n<<26); }
static uint32_t type(unsigned n) { return (n<<2)|3; }
static channel::Slots slots{6144ull<<20,0x300000,0x800000,4096,12,15,0};

static Snapshot example(unsigned id=0,unsigned list=3,unsigned queue=2,bool legacy=false) {
    Snapshot s{8,36,0x136000a1,0x540020,4096,
               {owner(0,list^1),instance(0),type(0),owner(3,list),instance(legacy?0:id),
                type(legacy?id+1:0x13)},{}};
    s.runMask[queue]=1u<<list;
    s.runMask[queue^1]=1u<<(list^1);
    return s;
}
static Snapshot next(Snapshot s) { ++s.ordinal; return s; }

static Routes verify(const Snapshot &s,unsigned index) {
    Routes r{};
    assert(decode(s,next(s),r));
    assert(r.generation==s.generation && r.ordinal==s.ordinal+1 && r.capacity==4096);
    assert(r.present==(1u<<index));
#ifdef ORCHARD_ROUTE_ORACLE
    auto matches=[&](const Engine &e,unsigned i) {
        return route_reference(s.device,s.runMask,s.queueInfo,s.channels,r.capacity,
                               i,e.number,e.list,e.queueMask);
    };
    assert(matches(r.graphics,copies) && matches(r.copy[index],index));
#endif
    return r;
}

static void reject(Snapshot a,Snapshot b) {
    Routes r{};
    r.generation=123;
    assert(!decode(a,b,r) && r.generation==123);
    Lane lane{0,9,6,9};
    assert(!dedicatedCopy(a,b,0,slots,lane) && lane.engine==9);
}
static void refuse(Snapshot a) { reject(a,next(a)); }

static void enableFields() {
    unsigned count=0;
    for (unsigned i=0;i<copies;++i) for (bool legacy:{false,true}) {
        if (legacy && i==3) continue;
        auto s=example(i,3,2,legacy);
        s.device[0]|=4|(12u<<9);
        for (unsigned e=1;e<15;++e) for (unsigned bit=0;bit<32;++bit)
            for (bool valid:{false,true}) for (bool intr:{false,true}) {
                s.device[3]=owner(e,3)|(bit<<9)|(valid?4:0)|(intr?0xf8008:0);
                top::Inventory parsed{};
                assert(top::parse(s.device,parsed) && parsed.copy[i].number==e);
                const auto mask=top::enableMask(s.device,parsed.copy[i].number);
                assert(mask==(valid?1u<<bit:0u));
                assert(top::enableMask(s.device,0)==4096);
                assert(!top::enableMask(s.device,15) && !top::enableMask(s.device,UINT32_MAX));
#ifdef ORCHARD_ROUTE_ORACLE
                assert(mask==enable_reference(s.device,i));
#endif
                ++count;
            }
    }
    auto s=example();
    s.device[3]|=4|(21u<<9);
    s.device[6]=s.device[3];
    assert(!top::enableMask(s.device,3));
    assert(count==12544);
    std::printf("GP106 TOP: %u reset ID and validity combinations. No device access.\n",count);
}

int main() {
    enableFields();
    unsigned count=0;
    for (unsigned i=0;i<copies;++i) for (unsigned list=0;list<16;++list)
        for (unsigned q=0;q<32;++q) for (bool legacy:{false,true}) {
            if (legacy && i==3) continue;
            const auto s=example(i,list,q,legacy);
            const auto r=verify(s,i);
            assert(r.dedicated==r.present && r.graphics.queueMask==(1u<<(q^1)));
            Lane lane{};
            assert(dedicatedCopy(s,next(s),i,slots,lane));
            assert(lane.instance==i && lane.engine==3 && lane.list==list && lane.pbdma==q);
            assert(!dedicatedCopy(s,next(s),i^1,slots,lane));
            ++count;
        }
    assert(count==3584);
    auto shared=[](Snapshot a) {
        auto info=verify(a,0);
        assert(!info.dedicated);
        Lane lane{};
        assert(!dedicatedCopy(a,next(a),0,slots,lane));
    };
    auto s=example();
    s.device[3]=owner(3,2); s.runMask[2]=0; shared(s); // same list as GR
    s=example(); s.runMask[2]|=4; shared(s); // one PBDMA serving two lists
    s=example(); s.runMask[0]=8; shared(s); // two queues for this list
    s=example(); s.device[6]=owner(5,3); s.device[7]=type(16); shared(s);
    s=example(); s.device[6]=owner(5,3); s.device[7]=type(0x61); shared(s);

    s=example();
    Routes r{};
    assert(!decode(s,s,r));
    Lane lane{};
    assert(!dedicatedCopy(s,next(s),copies,slots,lane));
    auto bad=slots; bad.runQueue=1;
    assert(!dedicatedCopy(s,next(s),0,bad,lane));
    bad=slots; bad.capacity=2048;
    assert(!dedicatedCopy(s,next(s),0,bad,lane));
    for (unsigned i=0;i<entries;++i) {
        auto b=next(s); b.device[i]^=4; reject(s,b);
    }
    for (unsigned i=0;i<queues;++i) {
        auto b=next(s); b.runMask[i]^=1; reject(s,b);
    }
    for (unsigned i=0;i<6;++i) {
        s=example(); s.device[i]=0; refuse(s);
        s=example(); s.device[i]=UINT32_MAX; refuse(s);
    }
    for (auto n:{0u,3u,33u,UINT32_MAX}) {
        s=example(); s.queueInfo=n; refuse(s);
    }
    for (auto n:{0u,234u,4097u,UINT32_MAX}) {
        s=example(); s.channels=n; refuse(s);
    }
    s=example(); s.generation=0; refuse(s);
    s=example(); s.ordinal=0; refuse(s);
    s=example(); s.ordinal=UINT64_MAX; refuse(s);
    s=example(); s.boot^=1; refuse(s);
    s=example(); reject(s,s); reject(s,next(next(s)));
    auto b=next(s); ++b.generation; reject(s,b);
    b=next(s); ++b.boot; reject(s,b);
    b=next(s); b.channels=2048; reject(s,b);
    b=next(s); b.queueInfo=4; reject(s,b);
    s=example(); s.device[5]|=1u<<31; refuse(s);
    s=example(); s.device[63]=owner(7,2); refuse(s);
    s=example(); s.device[3]=owner(0,3); refuse(s);
    s=example(); s.device[3]=owner(15,3); refuse(s);
    s=example(); s.device[3]&=~16u; refuse(s);
    s=example(); s.device[3]&=~32u; refuse(s);
    s=example(); s.device[4]=owner(2,3); refuse(s);
    s=example(); s.device[4]|=1u<<30; refuse(s);
    s=example(); s.device[4]=instance(4); refuse(s);
    s=example(); s.device[5]=type(0); refuse(s);
    s=example(); s.device[6]=owner(2,3); s.device[7]=type(1); refuse(s);
    s=example(); s.runMask[2]=0; refuse(s);
    s=example(); s.runMask[2]=UINT32_MAX; refuse(s);
    s=example(); s.runMask[4]=8; s.runMask[5]=8; refuse(s);
    s=example(); s.runMask[31]=8; s.queueInfo=5; refuse(s);
    printf("GP106 routing: %u dedicated layouts, 5 shared layouts, 96 inconsistent table pairs. CPU only.\n",count);
}
