// SPDX-License-Identifier: MIT
#include "gp106_copy_model.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <memory>

using namespace orchard::pascal;
using namespace orchard::pascal::copy;

#ifdef ORCHARD_COPY_ORACLE
extern "C" bool copy_reference(const uint8_t *, uint32_t);
extern "C" bool copy_reference_a(const uint8_t *, uint32_t);
#endif

using model::read;

static Plan plan() {
    Plan p{{6144ull<<20,0x300000,0x800000,4096,12,15,0},{},0xf908b2a1};
    for (unsigned i=0;i<pages;++i) p.io[i]=0xffff0000ull+i*0x53000;
    p.io[level2]=(1ull<<47)-4096;
    return p;
}

// A table entry is never itself an address to dereference on the host.
// Resolve it to the known owner or fail, including all unused entries.
static void mapping(const Plan &p,const Image &image) {
    const auto &b=image.host.block;
    assert(read(image.instance+8)==0x801800);
    assert(read(image.instance+0x48)==0x8006123407000ull);
    assert(read(image.instance+0x200)==(p.io[root]|0xc06));
    assert(read(image.instance+0x208)==(1ull<<40)-1);
    assert(read(image.instance+0xe4,4)==0);
    assert(read(image.runlist+8,4)==12 && read(image.runlist+12,4)==0x300);
    for (auto v:image.userd) assert(!v);
    constexpr uint64_t start=0x6123401000ull;
    for (unsigned level=root;level<=small;++level) {
        for (unsigned slot=0;slot<512;++slot) {
            uint64_t entry=read(b[level]+slot*8);
            if ((level==root && slot==0) ||
                (level==level2 && slot==start/(1ull<<38)) ||
                (level==level1 && slot==(start/(1ull<<29))%512) ||
                (level==level0 && slot==2*((start/(1ull<<21))%256)+1)) {
                assert((entry&255)==12 && (entry>>8)*4096==p.io[level+1]);
            } else if (level==small && slot<8 && slot%2) {
                const unsigned owner=slot/2;
                assert((entry&255)==((owner==0 || owner==3) ? 77 : 13));
                assert((entry>>8)*4096==p.io[owner]);
            } else assert(!entry);
        }
    }
}

static void hostPlans() {
    auto t=std::make_unique<Trial>();
    auto p=plan();
    p.io[level2]=(1ull<<40)-8192;
    p.system={0x1000,(1ull<<40)-4096,0x100800000ull};
    assert(!t->prepare(p)); // Mixing a VRAM grant with host pages is never valid.
    p.slots={0,0,0,4096,0,0,0};
    for (unsigned i=0;i<pages;++i) {
        auto x=p;
        x.io[i]=1ull<<40;
        assert(!t->prepare(x));
    }
    for (unsigned mask=0;mask<7;++mask) {
        auto x=p;
        if (!(mask&1)) x.system.instance=0;
        if (!(mask&2)) x.system.userd=0;
        if (!(mask&4)) x.system.list=0;
        assert(!t->prepare(x));
    }
    for (unsigned i=0;i<3;++i) {
        auto x=p;
        auto &field=i==0?x.system.instance:i==1?x.system.userd:x.system.list;
        field=1ull<<40;
        assert(!t->prepare(x));
        field=(1ull<<40)-1;
        assert(!t->prepare(x));
        field=i==0?p.system.userd:i==1?p.system.list:p.system.instance;
        assert(!t->prepare(x));
        for (auto io:p.io) {
            field=io;
            assert(!t->prepare(x));
        }
    }
    for (unsigned i=0;i<8;++i) {
        auto x=p;
        switch (i) {
        case 0: x.slots.vramBytes=6144ull<<20; break;
        case 1: x.slots.instanceVram=0x1000; break;
        case 2: x.slots.userdPoolVram=0x2000; break;
        case 3: x.slots.capacity=4095; break;
        case 4: x.slots.capacity=8192; break;
        case 5: x.slots.channel=1; break;
        case 6: x.slots.group=1; break;
        case 7: x.slots.runQueue=1; break;
        }
        assert(!t->prepare(x));
    }
    assert(t->prepare(p));
    const auto &image=*t->reference();
    assert(read(image.instance+8)==0xfffffff002ull && !read(image.runlist+8));
    assert(read(image.instance+0x200)==(p.io[root]|0xc06));
    assert(read(image.instance+0x208)==(1ull<<40)-4096);
    assert(read(image.instance+0x10,4)==0xc06f && read(image.instance+0x30,4)==0x102);
#ifdef ORCHARD_COPY_ORACLE
    assert(copy_reference_a(image.host.block[ring],p.tag));
    assert(!copy_reference(image.host.block[ring],p.tag));
    puts("All 4096 host control command bytes match pinned NVIDIA C06F and C0B5 fields.");
#endif
    auto data=std::make_unique<Data>(image.host);
    model::transfer(p.tag,*data,true);
    put32(data->block[fence]+releaseOffset,p.tag);
    assert(t->check(*data)==State::completed);
    assert(channel::pageWord(channel::Target::coherent,p.system.list)==0x20100800);
    assert(channel::pageWord(channel::Target::video,p.system.list)==0x100800);
    assert(channel::pageWord(static_cast<channel::Target>(3),p.system.list)==UINT32_MAX);
}

static void badPlans() {
    auto t=std::make_unique<Trial>();
    auto reject=[&](Plan p) { assert(!t->prepare(p) && !t->reference()); };
    auto p=plan();
    p.tag=0; reject(p);
    p.tag=UINT32_MAX; reject(p);
    p=plan(); p.slots.runQueue=2; reject(p);
    p=plan(); p.slots.instanceVram=p.slots.userdPoolVram; reject(p);
    for (unsigned i=0;i<pages;++i) {
        p=plan(); p.io[i]=0; reject(p);
        p.io[i]=1ull<<47; reject(p);
        p.io[i]=0x1111; reject(p);
        for (unsigned j=0;j<i;++j) { p.io[i]=p.io[j]; reject(p); }
    }
    assert(t->prepare(plan()));
}

int main() {
    hostPlans();
    badPlans();
    auto t=std::make_unique<Trial>();
    auto data=std::make_unique<Data>();
    auto p=plan();
    assert(!t->reference() && t->check(*data)==State::invalid);
    assert(t->prepare(p) && !t->prepare(p) && t->reference());
    const auto &image=*t->reference();
    assert(t->check(image.host)==State::invalid);
    mapping(p,image);
    *data=image.host;
    assert(t->check(*data)==State::initial);
    uint8_t *done=data->block[fence]+128;
    put32(done,p.tag);
    assert(t->check(*data)==State::invalid);
    put32(done,~p.tag);
#ifdef ORCHARD_COPY_ORACLE
    assert(copy_reference(data->block[ring],p.tag));
    assert(!copy_reference_a(data->block[ring],p.tag));
    assert(!copy_reference(data->block[ring],p.tag-1));
    puts("All 4096 command bytes match pinned NVIDIA C06F and C1B5 fields.");
#endif
    model::transfer(p.tag,*data);
    assert(t->check(*data)==State::invalid);
    put32(done,p.tag-1);
    assert(t->check(*data)==State::invalid);
    put32(done,p.tag);
    assert(t->check(*data)==State::completed);
    for (auto &b:data->block) for (auto &byte:b) {
        byte^=1;
        assert(t->check(*data)==State::invalid);
        byte^=1;
    }
    assert(t->check(*data)==State::completed);
    puts("C1B5: 3 pitched rows, 36864 corruptions rejected. Host memory only, no device access.");
}
