// SPDX-License-Identifier: MIT
#include "../gpu/gp106/GrProgram.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>

using namespace orchard::pascal::gr::program;
extern "C" unsigned replay_tables(const uint8_t *);
static Plan plan, before;
static unsigned stores, waits, idle, compute;
extern "C" void compare_step(unsigned index,unsigned stage,unsigned action,uint32_t offset,uint32_t value) {
    assert(index<steps);
    auto &s=plan.events[index];
    assert(unsigned(s.phase)==stage && unsigned(s.action)==action && s.offset==offset && s.value==value);
    if (action==0) {
        ++stores;
        if (stage==4 && offset==0x404488 && (value&0xffff)==0xc1c0) ++compute;
    } else if (action==1) ++idle;
    else { assert(action==2 && stage==2 && offset==0x400700 && value==4); ++waits; }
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
