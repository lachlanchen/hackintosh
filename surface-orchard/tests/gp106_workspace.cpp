// SPDX-License-Identifier: MIT
#include "../gpu/gp106/GrWorkspace.hpp"
#include <cassert>
#include <cstring>
#include <cstdio>
#include <vector>

using namespace orchard::pascal;
using namespace orchard::pascal::gr;

#ifdef ORCHARD_GR_ORACLE
extern "C" void reference_mapping(uint64_t,uint64_t,unsigned,unsigned,uint8_t *,uint8_t *,uint8_t *);
#endif

static channel::Image base;
static Overlay overlay;
static unsigned rejected, compared;

static void test(Topology t, size_t n, unsigned tables, uint64_t placement, bool stress) {
    Workspace w{};
    assert(workspace(t,n,w) && w.tables==tables);
    std::vector<uint8_t> data(n,0x76), memory(w.bytes+page,0xa5);
    Routing route{};
    auto &a=route.first;
    a={15,4,0x136000a1,1,{{0x409604,t.gpcs}}};
    for (unsigned g=0;g<t.gpcs;++g) {
        unsigned start=0x500000+0x8000*g;
        a.fields[a.count++]={start+0x2608,t.count[g]};
        for (unsigned p=0;p<ppcs;++p) a.fields[a.count++]={start+0xc30+4*p,t.mask[g][p]};
    }
    route.second=a;
    ++route.second.ordinal;
    assert(distribution(a,route.second,route.image));
    Input input{&route,15,{6ULL<<30,0x100000,0x400000,4096,47,7,1},{},2048,
                {placement,w.bytes},{data.data(),n,n}};
    for (unsigned i=0; i<vm::pages; i++) input.maps.training[i]=0x400000000ULL+i*page*13;
    input.maps.fifoIOVA=0x4f0000000ULL;
    assert(compose(input,base,overlay,memory.data(),memory.size()));
    auto valid=[&] { return inspect(input,base,overlay,memory.data(),memory.size()); };
    assert(valid() && channel::trace(input.maps,input.tag,base));
    for (size_t i=w.bytes; i<memory.size(); ++i) assert(memory[i]==0xa5);
#ifdef ORCHARD_GR_ORACLE
    Overlay expected{};
    std::vector<uint8_t> leaves(tables*page);
    memcpy(expected.instance,base.instance,page);
    memcpy(expected.pd0,base.training+vm::pd0*page,page);
    reference_mapping(placement,w.context.va,w.bytes/page-tables,tables,
                      expected.instance,expected.pd0,leaves.data());
    assert(!memcmp(&overlay,&expected,sizeof(expected)));
    assert(!memcmp(memory.data(),leaves.data(),leaves.size()));
#endif
    ++compared;
    if (!stress) return;
    auto fault=[&](uint8_t &value,unsigned bit=1) {
        value^=bit;
        assert(!valid());
        value^=bit;
        ++rejected;
    };
    for (unsigned i=0;i<tables;i++) {
        fault(overlay.pd0[i*16]);
        fault(overlay.pd0[i*16+8],4);
        fault(overlay.pd0[i*16+11]);
        fault(memory[i*page+1]);
        fault(memory[i*page],32);
    }
    for (size_t i=0; i<tables*page; i+=8) fault(memory[i]);
    for (unsigned i=0; i<8; ++i) {
        fault(overlay.instance[0x210+i]);
        fault(base.userd[0x88+i]);
        fault(overlay.pd0[238*16+8+i]);
    }
    const size_t patch=(w.tables*page)+(w.buffers.patch.va-w.buffers.pagePool.va);
    fault(memory[w.tables*page]);
    fault(memory[patch-1]);
    fault(memory[patch]);
    fault(memory[patch+page+0x14]);
    fault(memory[patch+page+0x1c]);
    fault(memory[w.bytes-1]);
    fault(base.runlist[12]);
    fault(base.instance[0x210]);
    fault(base.training[vm::small*page+3*8],32);
    fault(data[n-1]);
    assert(valid());
    auto invalid=[&](Input bad) {
        assert(!compose(bad,base,overlay,memory.data(),memory.size()));
        assert(valid());
        ++rejected;
    };
    auto pos=[&](uint64_t x) {
        Input v=input;
        v.reservation.offset=x;
        invalid(v);
    };
    pos(0);
    pos(placement-1);
    pos(input.slots.instanceVram);
    pos(input.slots.userdPoolVram-page);
    pos(input.slots.userdPoolVram+input.slots.capacity*channel::userdBytes-page);
    pos(input.slots.vramBytes-w.bytes+page);
    pos(UINT64_MAX-page+1);
    auto v=input;
    v.reservation.bytes-=page; invalid(v);
    v.reservation.bytes+=2*page; invalid(v);
    v=input; v.golden.bytes-=4; invalid(v);
    v=input; v.golden.data=memory.data()+page; invalid(v);
    v=input; v.golden.data=nullptr; invalid(v);
    v=input; v.slots.capacity=0; invalid(v);
    v=input; v.routing=nullptr; invalid(v);
    v=input; ++v.generation; invalid(v);
    Routing changed=route;
    v=input; v.routing=&changed;
    ++changed.first.ordinal;
    invalid(v);
    changed=route;
    changed.image.topology.mask[0][0]^=2;
    invalid(v);
    changed=route;
    changed.image.fields[2].value^=1;
    invalid(v);
    assert(!inspect(v,base,overlay,memory.data(),memory.size()));
    assert(!compose(input,base,overlay,reinterpret_cast<uint8_t *>(&route),w.bytes));
    assert(valid());
    assert(!compose(input,base,overlay,memory.data(),w.bytes-1));
    assert(!compose(input,base,overlay,base.training,memory.size()));
    assert(!inspect(input,base,overlay,memory.data(),w.bytes-1));
    assert(valid());
}

void workspaceTests() {
    const Topology minimal{1,{1},{{1,0,0}}};
    const Topology split{2,{5,5},{{3,12,16},{1,6,24}}};
    Topology maximum{};
    maximum.gpcs=6;
    for (unsigned i=0;i<maximum.gpcs;i++) { maximum.count[i]=5; maximum.mask[i][1]=31; }
    Workspace w;
    assert(workspace(minimal,page,w));
    const size_t edge=(1u<<21)-(w.bytes-w.tables*page-page);
    test(minimal,page,1,0x10000000,true);
    test(minimal,edge,1,0xfffff000,false);
    test(minimal,edge+4,2,0x100000000,true);
    test(split,0x31804,2,0x102300000,true);
    test(maximum,maxContext,14,0x110000000,false);
    assert(!workspace(split,page-1,w) && !workspace(split,maxContext+4,w));
    printf("GR workspace: %u layouts, %u rejected inputs and faults; 1/2/14 tables, preserved idle queue.\n",
           compared,rejected);
}
