// Link this against the real TrainingMemory.cpp with only its IOKit dependencies replaced.
#include "../gpu/gp106/TrainingMemory.hpp"
#include "../gpu/gp106/TrainingVM.hpp"
#include <cmath>
#include <cstdio>

using namespace orchard::pascal;
using fixture::bus;
using Sample=TrainingMemory::Sample;
static IOMapper mapper;
constexpr uint32_t tag=UINT32_MAX-steps;

static void clean() {
    assert(!bus.bytes && !bus.commands && !bus.allocations);
    assert(bus.releases==1 && bus.detaches==1);
    bus={};
}
static void ready(TrainingMemory &m) {
    IOReturn cleanup=-1;
    assert(m.prepare(mapper,tag,cleanup)==kIOReturnSuccess && cleanup==kIOReturnSuccess);
    assert(!m.rootIOVA() && bus.allocations==1);
    Sample out{};
    assert(m.readStep(0,out)==kIOReturnNotReady);
    assert(m.checkInitialImage()==kIOReturnSuccess && !bus.allocations);
    assert(m.rootIOVA()==0x100000000ull+2*vm::root*page);
}
static void deliver(unsigned index) {
    for (unsigned i=0;i<32;++i) {
        float w,y;
        auto slot=bus.bytes+weights+4*i;
        std::memcpy(&w,slot,4);
        std::memcpy(&y,bus.bytes+labels+4*i,4);
        assert(y==(int(i)-15)/8.0f);
        w=std::fma(y-w,0.25f,w);
        std::memcpy(slot,&w,4);
    }
    put32(bus.bytes+completion+index*rowStride,tag+index+1);
}
static void normal() {
    TrainingMemory m;
    IOReturn cleanup=-1;
    assert(m.prepare(mapper,0,cleanup)==kIOReturnBadArgument);
    assert(m.prepare(mapper,tag+1,cleanup)==kIOReturnBadArgument);
    ready(m);
    assert(m.prepare(mapper,1,cleanup)==kIOReturnBusy);
    for (unsigned i=0;i<steps;++i) {
        Sample out{};
        assert(m.readStep(i+1,out)==kIOReturnBadArgument);
        assert(m.readStep(i,out)==kIOReturnNotReady);
        deliver(i);
        assert(m.readStep(i,out)==kIOReturnSuccess && out.token==tag+i+1);
        assert(!std::memcmp(out.weightBits,bus.bytes+weights,sizeof(out.weightBits)));
        assert(m.readStep(i,out)==kIOReturnBadArgument);
    }
    assert(m.discard()==kIOReturnSuccess && !m.rootIOVA());
    clean();
}
static void corrupt(unsigned index,unsigned offset,int read=2) {
    TrainingMemory m;
    ready(m);
    Sample sample{};
    for (unsigned i=0;i<index;++i) {
        deliver(i);
        assert(m.readStep(i,sample)==kIOReturnSuccess);
    }
    deliver(index);
    bus.changeRead=bus.reads+read;
    bus.changeOffset=offset;
    const Sample previous=sample;
    assert(m.readStep(index,sample)==kIOReturnIOError && !m.rootIOVA());
    assert(!std::memcmp(&previous,&sample,sizeof(previous)));
    assert(m.readStep(index,sample)==kIOReturnNotReady);
    assert(m.discard()==kIOReturnSuccess);
    clean();
}
static void failures() {
    IOReturn cleanup=-1;
    for (int i=0;i<int(vm::pages);++i) {
        TrainingMemory m;
        bus.badSegment=i;
        bus.failComplete=true;
        assert(m.prepare(mapper,tag,cleanup)==kIOReturnNotAligned);
        assert(cleanup==kIOReturnNoResources && !m.rootIOVA());
        assert(m.discard()!=kIOReturnSuccess);
        assert(m.prepare(mapper,tag,cleanup)==kIOReturnNotReady);
        clean();
    }
    for (int i=0;i<2;++i) {
        TrainingMemory m;
        bus.failReference=i==0;
        bus.failPublish=i==1;
        bus.failDetach=true;
        assert(m.prepare(mapper,tag,cleanup)==(i ? kIOReturnIOError : kIOReturnNoMemory));
        assert(cleanup==kIOReturnBusy && !m.rootIOVA());
        clean();
    }
    for (int i=1;i<=3;++i) {
        TrainingMemory m;
        bus.failRead=i;
        if (i==1) {
            assert(m.prepare(mapper,tag,cleanup)==kIOReturnSuccess);
            assert(m.checkInitialImage()==kIOReturnIOError);
            assert(m.checkInitialImage()==kIOReturnNotReady);
        } else {
            ready(m);
            deliver(0);
            Sample sample{};
            assert(m.readStep(0,sample)==kIOReturnIOError && !sample.token);
        }
        assert(!m.rootIOVA() && m.discard()==kIOReturnSuccess);
        clean();
    }
}
int main() {
    normal();
    failures();
    for (unsigned i=0;i<steps;++i) {
        for (unsigned lane=0;lane<32;++lane) corrupt(i,weights+4*lane);
        corrupt(i,completion+i*rowStride,1);
        corrupt(i,completion+i*rowStride);
        if (i) corrupt(i,completion);
        if (i+1<steps) corrupt(i,completion+(i+1)*rowStride);
    }
    std::puts("PASS: host training memory lifecycle, 768 binary32 values, corruptions and cleanup failures.");
}
