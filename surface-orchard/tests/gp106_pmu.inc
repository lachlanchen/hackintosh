// SPDX-License-Identifier: MIT
#include "../gpu/gp106/PmuCapacity.hpp"
#include <cassert>
#include <cstdio>
#include <initializer_list>

#ifdef ORCHARD_VBIOS_NVGPU
extern "C" void nvgpu_power_fields(uint32_t *);
extern "C" uint32_t nvgpu_capacities(uint32_t);
#endif

namespace {
namespace pp = orchard::pascal::pmu;
using PState = pp::State;
constexpr pp::Field order[] = {pp::Field::engine, pp::Field::dma, pp::Field::idle,
                                pp::Field::control, pp::Field::capacity};
constexpr uint32_t initBlocks = (4u<<16)|9, bothBlocks = (20u<<16)|9;
struct PmuRead {
    uint32_t words[5] = {0,0,0,0,20|(9<<9)};
    unsigned used = 0, depth = 5, fail = 0, flip = 0;
    bool operator()(pp::Field field, uint32_t &value) {
        const unsigned index = used < depth ? used : 2*depth-1-used;
        assert(index < depth && field == order[index]);
        ++used;
        value = words[index] ^ (flip == used ? 1u : 0u);
        return fail != used;
    }
};
void pmuFail(PmuRead read, unsigned calls, uint32_t init=initBlocks, uint32_t both=bothBlocks) {
    pp::Evidence report{PState::unknown,12,34};
    assert(!pp::compare(read,init,both,true,report));
    assert(read.used == calls && report.state == PState::unknown && report.imem == 12 && report.dmem == 34);
}
unsigned powerInterrupts = 0;
void pmuCase(PmuRead read, PState state) {
    const unsigned n = read.depth*2;
    for (unsigned j=1;j<=n;++j) {
        auto bad = read;
        bad.fail = j;
        pmuFail(bad,j);
        ++powerInterrupts;
        if (j<=read.depth) continue;
        bad.fail = 0;
        bad.flip = j;
        pmuFail(bad,j);
        ++powerInterrupts;
    }
    pp::Evidence report{};
    assert(pp::compare(read,initBlocks,bothBlocks,true,report));
    assert(read.used==n && report.state==state && pp::valid(report,initBlocks,bothBlocks,true));
    if (state==PState::reset || state==PState::occupied) {
        assert(!report.imem && !report.dmem);
        report.imem=1;
    } else report.state=state==PState::sufficient ? PState::tooSmall : PState::sufficient;
    assert(!pp::valid(report,initBlocks,bothBlocks,true));
}
void checkPmu() {
    assert(!pp::valid({PState(17),0,0},initBlocks,0,false));
    assert(!pp::valid({PState::sufficient,0x10004,9},initBlocks,0,false));
    assert(!pp::valid({PState::sufficient,4,0x40009},initBlocks,0,false));
    assert(pp::encode({PState::sufficient,20,9})==0x40140009u);
#ifdef ORCHARD_VBIOS_NVGPU
    uint32_t nv[9]{};
    nvgpu_power_fields(nv);
    for (unsigned j=0;j<5;++j) assert(nv[j]==pp::page+uint32_t(order[j]));
    assert(nv[5]==pp::resetOn && nv[6]==pp::resetOff && nv[7]==pp::scrubCode && nv[8]==pp::scrubData);
#endif
    pmuFail({},0,0);
    pmuFail({},0,initBlocks,0);
    pmuFail({},0,initBlocks,initBlocks-1);
    pmuCase({},PState::sufficient);
    PmuRead small;
    small.words[4]=4|(9<<9);
    pmuCase(small,PState::tooSmall);
    pp::Evidence out{};
    assert(pp::compare(small,initBlocks,0,false,out) && out.state==PState::sufficient);
    for (unsigned index=0;index<5;++index) {
        for (auto value:{UINT32_MAX,0xbadf5040u,0xdead1234u}) {
            PmuRead read;
            read.words[index]=value;
            pmuFail(read,index+1);
        }
    }
    for (unsigned index=0;index<4;++index) {
        for (unsigned bit=0;bit<32;++bit) {
            PmuRead read;
            read.words[index]=1u<<bit;
            if (!index && bit) pmuFail(read,1);
            else if (index==1 && bit!=1 && bit!=2) pmuCase(read,PState::sufficient);
            else {
                read.depth=index+1;
                pmuCase(read,index ? PState::occupied : PState::reset);
            }
        }
    }
    for (unsigned i=0;i<512;++i) for (unsigned d=0;d<512;++d) {
        PmuRead read;
        read.words[4]=i|(d<<9)|(0x2au<<24);
#ifdef ORCHARD_VBIOS_NVGPU
        assert(nvgpu_capacities(read.words[4])==(i|(d<<16)));
#endif
        if (!i || !d) pmuFail(read,5);
        else {
            assert(pp::compare(read,initBlocks,bothBlocks,true,out) && read.used==10);
            assert(out.imem==i && out.dmem==d);
            assert(out.state==((i>=20 && d>=9) ? PState::sufficient : PState::tooSmall));
        }
    }
    std::printf("GP106 PMU: 262144 size pairs, %u interrupted samples. Host only.\n",powerInterrupts);
}
}
