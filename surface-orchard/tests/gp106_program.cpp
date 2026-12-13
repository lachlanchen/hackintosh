// SPDX-License-Identifier: MIT
#include "../gpu/gp106/GrProgram.hpp"
#include "../gpu/gp106/GrBound.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>

using namespace orchard::pascal::gr::program;
extern "C" unsigned replay_tables(const uint8_t *);
static Plan plan, before;
static unsigned stores, waits, idle, compute;
namespace gr=orchard::pascal::gr;
static gr::bound::Sequence sequence;
static unsigned compared;
extern "C" unsigned replay_bound(const uint8_t *,const uint32_t *,const uint32_t *,const uint64_t *,uint32_t);
extern "C" void compare_update(unsigned index,unsigned kind,uint32_t key,uint32_t mask,uint32_t value) {
    gr::bound::Op got{};
    assert(index==compared++ && sequence.next(got));
    assert(unsigned(got.kind)==kind && got.key==key && got.mask==mask && got.value==value);
}
extern "C" void compare_step(unsigned index,unsigned stage,unsigned action,uint32_t offset,uint32_t value) {
    if (stage==5) {
        compare_update(index,action,offset,action==2 ? value : 0,action==2 ? 0 : value);
        return;
    }
    assert(index<steps);
    auto &s=plan.events[index];
    assert(unsigned(s.phase)==stage && unsigned(s.action)==action && s.offset==offset && s.value==value);
    if (action==0) {
        ++stores;
        if (stage==4 && offset==0x404488 && (value&0xffff)==0xc1c0) ++compute;
    } else if (action==1) ++idle;
    else { assert(action==2 && stage==2 && offset==0x400700 && value==4); ++waits; }
}

static void firstContext(const Tables &tables,const uint8_t *data) {
    unsigned total=0;
    for (unsigned code=0;code<243;++code) {
        gr::Routing route{};
        auto &sample=route.first;
        sample={81,3,0x136000a1,1,{{0x409604,2}}};
        uint32_t keys[9],values[9];
        for (unsigned g=0;g<2;++g) {
            unsigned x=g ? 242-code : code;
            const unsigned base=0x500000+0x8000*g;
            sample.fields[sample.count++]={base+0x2608,5};
            unsigned masks[3]{};
            for (unsigned j=0;j<5;++j) { masks[x%3]|=1u<<j; x/=3; }
            for (unsigned p=0;p<3;++p) sample.fields[sample.count++]={base+0xc30+p*4,masks[p]};
        }
        for (unsigned i=0;i<9;++i) {
            keys[i]=sample.fields[i].key;
            values[i]=sample.fields[i].value;
        }
        route.second=sample;
        ++route.second.ordinal;
        assert(gr::distribution(sample,route.second,route.image));
        gr::PatchPage patch;
        gr::Workspace w{};
        const auto &t=route.image.topology;
        const unsigned size=0x3000+code*4;
        assert(gr::workspace(t,size,w) && gr::encode(t,w.buffers,patch));
        const uint64_t buffers[]={w.buffers.pagePool.va,w.buffers.bundle.va,w.buffers.attrib.va};
        uint32_t timeout=code==242 ? UINT32_MAX-1 : code*65537;
        gr::bound::Source src{&tables,&plan,&route,&patch,sample.generation,size,timeout};
        assert(sequence.start(src));
        compared=0;
        unsigned count=replay_bound(data,keys,values,buffers,timeout);
        gr::bound::Op end{};
        assert(count==compared && count==sequence.count() && sequence.exhausted() && !sequence.next(end));
        total+=count;
        // A failed restart cannot expose an earlier ready sequence.
        for (unsigned i=0;i<7;++i) {
            auto bad=src;
            assert(sequence.start(src));
            if (i==0) ++bad.generation;
            if (i==1) bad.timeout=UINT32_MAX;
            if (i==2) ++bad.bytes;
            if (i==3) ++route.second.ordinal;
            if (i==4) ++route.image.fields[0].value;
            if (i==5) patch[17]^=1;
            if (i==6) plan.events[steps-1].value^=1;
            assert(!sequence.start(bad) && !sequence.count() && !sequence.next(end));
            if (i==3) --route.second.ordinal;
            if (i==4) --route.image.fields[0].value;
            if (i==5) patch[17]^=1;
            if (i==6) plan.events[steps-1].value^=1;
        }
    }
    printf("Matched %u bound-context operations across 243 layouts; rejected 1701 faults.\n",total);
}

int main() {
    constexpr unsigned a=312*8,b=518*12,c=960*8,d=1536*8,total=a+b+c+d;
    alignas(8) static uint8_t storage[total+1];
    auto data=storage+1; // Deliberately unaligned on the native side.
    assert(fread(data,1,total,stdin)==total && fgetc(stdin)==EOF && !ferror(stdin));
    Tables tables{{data,a},{data+a,b},{data+a+b,c},{data+a+b+c,d}};
    assert(encode(tables,plan) && matches(tables,plan));
    assert(replay_tables(data)==steps);
    assert(stores==3776 && waits==960 && idle==4 && compute==8);
    firstContext(tables,data);
    printf("Matched %u stores, %u bundle waits, %u idle points; %u compute methods.\n",
           stores,waits,idle,compute);
    before=plan;
    unsigned failed=0;
    auto reject=[&]() {
        assert(!encode(tables,plan) && !matches(tables,plan));
        assert(!memcmp(&plan,&before,sizeof(plan)));
        ++failed;
    };
    Bytes *inputs[]={&tables.noncontext,&tables.context,&tables.bundle,&tables.methods};
    for (Bytes *p:inputs) {
        auto original=*p;
        p->p=nullptr; reject();
        p->p=reinterpret_cast<const uint8_t *>(&plan); reject();
        *p=original; --p->size; reject();
        *p=original; ++p->size; reject();
        *p=original;
    }
    const unsigned faults[]={0,2,3,a,a+4,a+b-8,a+b+3,a+b+c-5,a+b+c,
                             a+b+c+1511*8,a+b+c+1528*8,total-8,total-5};
    for (unsigned index:faults) {
        const unsigned mask=index==2 ? 2 : index==total-5 ? 128 : 1;
        data[index]^=mask;
        reject();
        data[index]^=mask;
    }
    assert(matches(tables,plan));
    for (auto &step:plan.events) {
        const auto good=step;
        step.phase=Phase((unsigned(good.phase)+1)%5);
        assert(!matches(tables,plan));
        step=good;
        step.action=Action((unsigned(good.action)+1)%3);
        assert(!matches(tables,plan));
        step=good;
        step.offset^=4;
        assert(!matches(tables,plan));
        step=good;
        step.value^=1;
        assert(!matches(tables,plan));
        step=good;
    }
    assert(matches(tables,plan));
    printf("Rejected %u input faults and %zu changed event fields. No PCI or GPU access.\n",failed,4*steps);
}
