// SPDX-License-Identifier: MIT
#include "../gpu/gp106/EngineRoute.hpp"
#include "../gpu/gp106/FalconRoute.hpp"
#include <cassert>
#include <cstdio>
#include <initializer_list>
#ifdef ORCHARD_GP106_TOP
using u32=uint32_t;
#include "hw_top_gp106.h"
#endif

using namespace orchard::pascal;
using namespace orchard::pascal::route;

#ifdef ORCHARD_ROUTE_ORACLE
extern "C" uint32_t enable_reference(const uint32_t *,unsigned);
extern "C" bool domain_reference(const uint32_t *,unsigned,unsigned,unsigned,unsigned);
extern "C" bool sec2_reference(const uint32_t *,unsigned,unsigned,unsigned,unsigned);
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

static void domainFields() {
    auto s=example(2);
    const auto clean=s;
    unsigned accepted=0,wide=0;
    for (unsigned reset=0;reset<32;++reset) for (unsigned irq=0;irq<32;++irq)
        for (unsigned fault=0;fault<128;++fault) {
            s.device[3]=owner(3,3)|12|(reset<<9)|(irq<<15);
            s.device[4]=instance(2)|4|(fault<<3);
#ifdef ORCHARD_ROUTE_ORACLE
            assert(domain_reference(s.device,2,reset,irq,fault));
#endif
#ifdef ORCHARD_GP106_TOP
            assert(top_device_info_reset_v(s.device[3]) && top_device_info_intr_v(s.device[3]));
            assert(top_device_info_reset_enum_v(s.device[3])==reset);
            assert(top_device_info_intr_enum_v(s.device[3])==irq);
            assert(top_device_info_data_fault_id_v(s.device[4])==top_device_info_data_fault_id_valid_v());
            assert(top_device_info_data_fault_id_enum_v(s.device[4])==(fault&31));
#endif
            Assignment out{};
            const bool ok=dedicatedAssignment(s,next(s),2,out);
            if (fault<32) {
                const Assignment expected{{2,3,3,2},4096,{1u<<reset,1u<<irq,1u<<fault}};
                assert(ok && out.domains.valid() && out==expected);
                ++accepted;
            } else {
                assert(!ok && out==Assignment{});
                ++wide;
            }
        }
    auto rejects=[](const Snapshot &a,const Snapshot &b) {
        const Assignment sentinel{{1,1,1,1},1024,{2,1,4}};
        auto result=sentinel;
        assert(!dedicatedAssignment(a,b,2,result) && result==sentinel);
    };
    for (unsigned n=0;n<32;++n) {
        const unsigned other=(n+1)%32;
        s=clean;
        s.device[3]|=12|(n<<9)|(n<<15);
        s.device[4]|=4|(n<<3);
        s.device[0]|=12|(other<<9)|(other<<15);
        s.device[1]|=4|(other<<3);
        Assignment d{};
        assert(dedicatedAssignment(s,next(s),2,d));
        assert(!dedicatedAssignment(s,next(s),0,d));
        for (unsigned i=0;i<12;++i) {
            auto bad=s;
            switch (i) {
            case 0: bad.device[3]&=~4u; break;
            case 1: bad.device[3]&=~8u; break;
            case 2: bad.device[4]&=~4u; break;
            case 3: bad.device[0]=owner(0,2)|4|(n<<9); break;
            case 4: bad.device[0]=owner(0,2)|8|(n<<15); break;
            case 5: bad.device[1]=instance(0)|4|(n<<3); break;
            case 6: bad.device[6]=6|(n<<9); break; // no PFIFO route
            case 7: bad.device[6]=10|(n<<15); break;
            case 8: bad.device[6]=0x80000002; bad.device[7]=5|(n<<3); break;
            case 9: bad.device[1]|=1u<<9; break;
            case 10: bad.runMask[2]|=1u<<2; break;
            case 11: bad.device[3]^=1u<<21; break;
            }
            rejects(bad,next(bad));
            rejects(s,next(bad));
        }
        // Field order is not significant inside a validated chain.
        const auto swap=s.device[4]; s.device[4]=s.device[3]; s.device[3]=swap;
        Assignment result{};
        assert(dedicatedAssignment(s,next(s),2,result) && result==d);
    }
    assert(accepted==32768 && wide==98304);
    std::printf("GP106 domains: %u triples, %u wide IDs and 768 refusals. No device.\n",accepted,wide);
}

static void secureController() {
    using namespace orchard::pascal::frame::acr;
    auto s=example();
    auto add=[&](unsigned r,unsigned i,unsigned f) {
        s.device[6]=0x8000000eu|(r<<9)|(i<<15);
        s.device[7]=0x80087005u|(f<<3);
        s.device[8]=type(13);
    };
    Controllers answer{};
    assert(!controllers(s,next(s),answer));
    unsigned paths=0;
    for (unsigned r=0;r<32;++r) for (unsigned i=0;i<32;++i) for (unsigned f=0;f<32;++f) {
        add(r,i,f);
        const bool permitted=r!=13 && i!=24;
        const Domains d{1u<<r,1u<<i,1u<<f};
        assert(controllers(s,next(s),answer)==permitted);
        if (permitted) {
            assert(answer.generation==s.generation && answer.ordinal==s.ordinal+1 && answer.sec2==d);
            ++paths;
        }
#ifdef ORCHARD_ROUTE_ORACLE
        assert(sec2_reference(s.device,sec2Page,r,i,f));
#endif
#ifdef ORCHARD_GP106_TOP
        const unsigned data=s.device[7];
        assert((top_device_info_data_pri_base_v(data)<<top_device_info_data_pri_base_align_v())==sec2Page);
        assert(top_device_info_data_inst_id_v(data)==0 && top_device_info_data_fault_id_v(data));
        assert(top_device_info_data_fault_id_enum_v(data)==f);
#endif
    }
    add(2,9,22);
    for (unsigned n=0;n<4096;++n) {
        auto shifted=s;
        shifted.device[7]=(shifted.device[7]&~0xfff000u)|(n<<12);
        assert(controllers(shifted,next(shifted),answer)==(n==sec2Page/4096));
    }
    for (unsigned i=0;i<16;++i) {
        auto bad=s;
        switch (i) {
        case 0: bad.device[7]|=1u<<26; break;
        case 1: bad.device[7]|=1u<<8; break;
        case 2: bad.device[7]&=~4u; break;
        case 3: bad.device[6]&=~4u; break;
        case 4: bad.device[6]&=~8u; break;
        case 5: bad.device[8]=type(12); break;
        case 6: bad.device[6]|=32; break;
        case 7: bad.device[7]=0x8010a005; break;
        case 8: bad.device[7]|=1u<<30; break;
        case 9: bad.device[0]|=4|(2u<<9); break;
        case 10: bad.device[3]|=8|(9u<<15); break;
        case 11: bad.device[4]|=4|(22u<<3); break;
        case 12: bad.device[1]=0x80087001; break;
        case 13: bad.device[4]=0x8010a001; break;
        case 14: for (unsigned j=6;j<9;++j) bad.device[j+3]=s.device[j]; break;
        case 15: bad.device[9]=6|(2u<<9); break; // no runlist
        }
        answer.generation=707;
        assert(!controllers(bad,next(bad),answer) && answer.generation==707);
        assert(!controllers(s,next(bad),answer) && answer.generation==707);
    }
    assert(paths==30752);
    std::printf("SEC2: %u distinct routes, all 4096 pages, 32 changes and domain conflicts.\n",paths);
}

int main() {
    secureController();
    enableFields();
    domainFields();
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
