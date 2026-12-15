// SPDX-License-Identifier: MIT
#include "../gpu/gp106/CopyTrial.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <memory>

using namespace orchard::pascal;
using namespace orchard::pascal::copy;

#ifdef ORCHARD_COPY_ORACLE
extern "C" bool copy_reference(const uint8_t *, uint32_t);
#endif

static uint64_t read(const uint8_t *p, unsigned count=8) {
    uint64_t n=0;
    for (unsigned i=0;i<count;++i) n |= uint64_t(p[i])<<(i*8);
    return n;
}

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

static void transfer(const Plan &p,Data &d) {
    // Model only the one checked-in operation. Validate the entire
    // command stream before indexing local arrays with decoded fields.
    const uint8_t *fifo=d.block[ring];
    auto word=[&](unsigned i) { return uint32_t(read(fifo+2048+4*i,4)); };
    assert(read(fifo)==(0x6123407800ull|(2ull<<42)));
    assert(read(fifo+8)==(0x6123407808ull|(15ull<<42)));
    for (unsigned i=16;i<2048;++i) assert(!fifo[i]);
    for (unsigned i=2116;i<4096;++i) assert(!fifo[i]);
    assert(word(0)==0x20018000 && word(1)==0xc1b5 && word(2)==0x20038090);
    assert(word(3)==0x61 && word(4)==0x23405080 && word(5)==p.tag);
    assert(word(6)==0x20088100 && word(7)==0x61 && word(8)==0x23401080);
    assert(word(9)==0x61 && word(10)==0x23403100);
    assert(word(11)==1088 && word(12)==1152 && word(13)==1024 && word(14)==3);
    assert(word(15)==0x200180c0 && word(16)==0x38e);
    for (unsigned y=0;y<word(14);++y) {
        auto from=d.block[source]+(word(8)&4095)+y*word(11);
        auto to=d.block[destination]+(word(10)&4095)+y*word(12);
        for (unsigned i=0;i<word(13);++i) assert(from[i]!=to[i]);
        std::memcpy(to,from,word(13));
    }
    assert(read(d.block[fence]+128,4)==~p.tag);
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
    assert(!copy_reference(data->block[ring],p.tag-1));
    puts("All 4096 command bytes match pinned NVIDIA C06F and C1B5 fields.");
#endif
    transfer(p,*data);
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
