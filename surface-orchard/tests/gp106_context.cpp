// SPDX-License-Identifier: MIT
#include "../gpu/gp106/GrContext.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>

using namespace orchard::pascal;
using namespace orchard::pascal::gr;

#ifdef ORCHARD_GR_ORACLE
extern "C" void reference_gr(unsigned, const unsigned *, const unsigned (*)[3], const uint64_t *,
                             const uint32_t *, unsigned, uint8_t *, uint8_t *, unsigned *, unsigned *);
#endif

static uint32_t seed[2*page/4];
static uint8_t output[sizeof(seed)+1];
static PatchPage records;
static unsigned compared, refused;

static Layout layout(unsigned attr, uint64_t va) {
    return {{va, poolBytes}, {va+poolBytes, bundleBytes},
            {va+poolBytes+bundleBytes+page, (attr+page-1)&~(page-1)},
            {va+poolBytes+bundleBytes, page}};
}

static bool untouched(const uint8_t *data, unsigned length) {
    for (unsigned i=0;i<length;++i) if (data[i]!=0xa5) return false;
    return true;
}

static uint32_t word(const uint8_t *p) {
    uint32_t v;
    memcpy(&v,p,sizeof(v));
    return v;
}

static void compare(Topology t,unsigned n) {
    Requirements r{};
    assert(requirements(t,r) && r.patchPairs>=26 && r.patchPairs<=145 && !(r.attribBytes%128));
    auto m=layout(r.attribBytes,0x100000000ULL+n*0x1000000ULL);
    // Compare each encoded address at the highest legal 40-bit placement.
    Region *regions[]={&m.pagePool,&m.bundle,&m.attrib,&m.patch};
    if ((n&7)<4) {
        auto &end=*regions[n&7];
        end.va=vaLimit-end.extent;
    }
    memset(records,0xa5,page);
    assert(encode(t,m,records) && verify(t,m,records));
    const unsigned bytes=page+4*(n%1025);
    for (unsigned i=0;i<bytes/4;i++) seed[i]=n+0x01020304u*i;
    Template temporary{reinterpret_cast<const uint8_t *>(seed),bytes,bytes};
    memset(output,0xa5,sizeof(output));
    assert(specialize(t,m,records,temporary,output,sizeof(output)));
    assert(untouched(output+bytes,sizeof(output)-bytes));
    assert(word(output+0x10)==r.patchPairs && word(output+0x14)==uint32_t(m.patch.va));
    assert(word(output+0x18)==m.patch.va>>32 && word(output+0x1c)==1);
    assert(!word(output+0x20) && !word(output+0x28) && !word(output+0x2c));
    assert(!word(output+0xf4) && !word(output+0xf8));
    for (unsigned i=0;i<bytes;++i)
        if (i<0x10 || (i>=0x24 && i<0x28) || (i>=0x30 && i<0xf4) || i>=0xfc)
            assert(output[i]==temporary.data[i]);
#ifdef ORCHARD_GR_ORACLE
    unsigned pairs,attr;
    uint8_t golden[sizeof(seed)];
    PatchPage patch;
    const uint64_t addresses[]={m.pagePool.va,m.bundle.va,m.attrib.va,m.patch.va};
    reference_gr(t.gpcs,t.count,t.mask,addresses,seed,bytes,patch,golden,&pairs,&attr);
    assert(pairs==r.patchPairs && attr==r.attribBytes && !memcmp(patch,records,page));
    assert(!memcmp(output,golden,bytes));
#endif
    ++compared;
}

static void topologies() {
    // Exhaust all five TPC selectors (absent or assigned to one of three
    // PPCs). Additional GPCs use different layouts to vary the global peak.
    for (unsigned gpcs=1;gpcs<=maxGPC;gpcs++) {
        for (unsigned bits=1;bits<1024;bits++) {
            Topology t{gpcs,{},{}};
            for (unsigned g=0;g<gpcs;g++) {
                unsigned v=1+(bits-1+71*g)%1023;
                for (unsigned unit=0;unit<maxTPC;++unit,v>>=2) {
                    if (!(v&3)) continue;
                    ++t.count[g];
                    t.mask[g][(v&3)-1]|=1u<<unit;
                }
            }
            compare(t,bits+gpcs*1024);
        }
    }
}

static void negative() {
    const Topology t{2,{5,5},{{3,12,16},{1,6,24}}};
    Requirements r{};
    assert(requirements(t,r) && r.patchPairs==61 && r.attribBytes==(0xc00*10+0xba8*12)*32);
    const auto m=layout(r.attribBytes,0x8000000000ULL);
    auto reject=[&](Topology topo,Layout mem) {
        memset(records,0xa5,page);
        assert(!encode(topo,mem,records) && untouched(records,page));
        ++refused;
    };
    auto u=t;
    u.gpcs=0; reject(u,m);
    u.gpcs=7; reject(u,m);
    u.gpcs=1; reject(u,m);
    u=t; u.mask[0][0]=2; reject(u,m);
    u=t; u.mask[0][1]|=1; reject(u,m);
    u=t; u.mask[0][1]=0x24; reject(u,m);
    u=t; u.mask[2][0]=1; reject(u,m);
    u=t; u.count[0]=6; reject(u,m);
    u=t; u.count[1]=0; reject(u,m);
    for (auto field:{&Layout::pagePool,&Layout::bundle,&Layout::attrib,&Layout::patch}) {
        auto v=m;
        auto &x=v.*field;
        x.va=0; reject(t,v);
        x.va=UINT64_MAX; reject(t,v);
        x.va=vaLimit; reject(t,v);
        x.va=vm::arena.gpuBase; reject(t,v);
        x.va=channel::fifoVA; reject(t,v);
        x.va=(m.*field).va+1; reject(t,v);
        x.va=field==&Layout::patch ? m.attrib.va : m.patch.va; reject(t,v);
        x.va=(m.*field).va; x.extent-=1; reject(t,v);
        x.extent+=page+1; reject(t,v);
        if (field!=&Layout::patch) { x=m.*field; x.va=vaLimit-page; reject(t,v); }
    }
    assert(encode(t,m,records));
    auto src=reinterpret_cast<uint8_t *>(seed);
    const Template base{src,page,page};
    memset(output,0xa5,sizeof(output));
    auto refuse=[&](Template data,size_t cap=page) {
        assert(!specialize(t,m,records,data,output,cap) && untouched(output,sizeof(output)));
        ++refused;
    };
    refuse({nullptr,page,page});
    refuse({src,page,page+4});
    refuse({src,256,256});
    refuse({src,page+1,page+1},page+1);
    refuse({src,maxContext+4,maxContext+4},maxContext+4);
    refuse({records,page,page});
    refuse({output+4,page,page});
    refuse(base,page-1);
    memset(seed,0,sizeof(seed)); refuse(base);
    memset(seed,0xff,sizeof(seed)); refuse(base);
    memset(seed,0x83,sizeof(seed));
    assert(!specialize(t,m,records,base,nullptr,page));
    assert(!specialize(t,m,records,base,src+4,page));
    assert(!specialize(t,m,records,base,records,page));
    for (unsigned i=0;i<page;++i) {
        records[i]^=1u<<(i%8);
        assert(!verify(t,m,records));
        refuse(base);
        records[i]^=1u<<(i%8);
    }
    assert(verify(t,m,records));
}

void workspaceTests();

int main() {
    topologies();
    negative();
    workspaceTests();
#ifdef ORCHARD_GR_ORACLE
    puts("Matched pinned Linux context patch, sizes and all output bytes.");
#endif
    printf("Pascal GR: %u synthetic layouts, %u rejected inputs including 4096 patch mutations. No device.\n",
           compared,refused);
}
