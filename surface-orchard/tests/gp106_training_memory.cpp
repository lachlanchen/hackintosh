// Link the real memory and run code with only IOKit and the channel replaced.
#include "../gpu/gp106/TrainingMemory.hpp"
#include "../gpu/gp106/TrainingRun.hpp"
#include "../gpu/gp106/TrainingVM.hpp"
#include <cmath>
#include <cstdio>
#include <initializer_list>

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
        assert(m.prepare(mapper,tag,cleanup)==kIOReturnSuccess);
        bus.shiftSegment=i;
        assert(m.checkInitialImage()==kIOReturnIOError && !m.rootIOVA());
        bus.shiftSegment=-1;
        assert(m.checkInitialImage()==kIOReturnNotReady && !m.rootIOVA());
        assert(m.discard()==kIOReturnSuccess);
        clean();
    }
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
using State=TrainingRun::State;
using Result=TrainingRun::Result;
using Release=TrainingRun::Release;
struct SimulatedChannel final : TrainingChannel {
    TrainingMemory memory;
    uint64_t now=100, root=0;
    unsigned submitted=0, stops=0, held=0;
    bool claimed=false, failBind=false, bad=false, failSubmit=false, stopFails=false;
    uint64_t delayUs=0;
    SimulatedChannel() {
        IOReturn cleanup;
        assert(memory.prepare(mapper,tag,cleanup)==kIOReturnSuccess);
    }
    uint64_t monotonicUs() const override { return now; }
    TrainingMemory &backing() override { return memory; }
    bool claimFreshBacking() override {
        bool fresh=!claimed;
        claimed=true;
        return fresh;
    }
    bool bindVerifiedContext(uint64_t r) override {
        assert(claimed && r && r==memory.rootIOVA() && !root && !held);
        root=r;
        return !failBind;
    }
    bool healthy(uint64_t r) const override { return root && root==r && !bad && !held; }
    bool fetched() const override { return submitted != 0; }
    IOReturn releaseBacking() override { return memory.discard(); }
    bool submitOne(FifoEntry entry, SubmissionWindow window) override {
        assert(window.open(now) && window.duration <= TrainingRun::stepUs);
        FifoEntry expected{};
        assert(healthy(memory.rootIOVA()) && fifoEntry(vm::arena,submitted,expected));
        assert(entry.lo==expected.lo && entry.hi==expected.hi);
        assert(!OSReadLittleInt32(bus.bytes,completion+submitted*rowStride));
        if (submitted) assert(OSReadLittleInt32(bus.bytes,completion+(submitted-1)*rowStride)==tag+submitted);
        ++submitted;
        now+=delayUs;
        return !failSubmit;
    }
    bool quiesceAndUnbind() override {
        assert(++stops==1 && root && !held && bus.bytes && !bus.releases);
        if (stopFails) return false;
        root=0;
        return true;
    }
    void quarantine() override {
        assert(++held==1 && root && !bus.releases && bus.bytes);
    }
    void simulateRecovery() {
        assert(held && bus.bytes && !bus.releases);
        root=0; // Test-only external reset, not an operation exposed to the runner.
        assert(memory.discard()==kIOReturnSuccess);
    }
};

static void completeRun(bool stopFails, bool mapFails) {
    SimulatedChannel c;
    c.stopFails=stopFails;
    bus.failComplete=mapFails;
    TrainingRun run(c);
    run.advance();
    TrainingRun second(c);
    second.advance();
    assert(second.result()==Result::busy && second.release()==Release::unclaimed && !c.stops && bus.bytes);
    for (unsigned i=0;i<steps;++i) {
        assert(run.state()==State::ready && run.verifiedSteps()==i);
        run.advance();
        assert(run.state()==State::waiting && c.submitted==i+1);
        c.now+=100;
        run.advance();
        assert(run.state()==State::waiting && c.submitted==i+1);
        deliver(i);
        run.advance();
        assert(run.verifiedSteps()==i+1);
    }
    run.advance();
    run.cancel();
    assert(run.result()==Result::weightsVerified && run.state()==State::finished && c.stops==1);
    assert(run.passed()==(!stopFails && !mapFails));
    assert(run.release()==(stopFails ? Release::quarantined : mapFails ? Release::mappingFailed : Release::released));
    if (stopFails) c.simulateRecovery();
    clean();
}

static void interrupted(Result expected, bool stopFails) {
    SimulatedChannel c;
    c.stopFails=stopFails;
    TrainingRun run(c);
    if (expected==Result::initialImage) bus.failRead=1;
    c.failBind=expected==Result::binding;
    run.advance();
    if (run.state()==State::ready) {
        if (expected==Result::stale) deliver(0);
        c.failSubmit=expected==Result::submission;
        run.advance();
    }
    if (run.state()==State::waiting) {
        if (expected==Result::cancelled) run.cancel();
        if (expected==Result::timeout) c.now+=TrainingRun::stepUs;
        if (expected==Result::channelFault) c.bad=true;
        if (expected==Result::clockFault) --c.now;
        if (expected==Result::readback) bus.failRead=bus.reads+1;
        run.advance();
    }
    unsigned sent=c.submitted;
    run.advance();
    run.cancel();
    assert(run.result()==expected && run.state()==State::finished && !run.passed());
    assert(!run.verifiedSteps() && sent==c.submitted && sent<=1);
    assert(sent==(expected==Result::initialImage || expected==Result::binding || expected==Result::stale ? 0u : 1u));
    assert(c.stops==(expected==Result::initialImage ? 0u : 1u));
    if (stopFails && c.stops) {
        assert(run.release()==Release::quarantined);
        c.simulateRecovery();
    } else assert(run.release()==Release::released);
    clean();
}

static void runBounds() {
    {
        SimulatedChannel c;
        TrainingRun run(c);
        run.cancel();
        run.advance();
        assert(run.result()==Result::cancelled && run.release()==Release::unclaimed);
        assert(!c.claimed && !c.stops && c.memory.discard()==kIOReturnSuccess);
        clean();
    }
    {
        SimulatedChannel c;
        { TrainingRun run(c); run.advance(); run.advance(); }
        assert(c.held==1 && c.submitted==1 && !c.stops);
        c.simulateRecovery();
        clean();
    }
    {
        SimulatedChannel c;
        TrainingRun run(c);
        run.advance();
        c.now+=TrainingRun::totalUs;
        run.advance();
        assert(run.result()==Result::timeout && !c.submitted && c.stops==1);
        clean();
    }
    {
        SimulatedChannel c;
        c.now=UINT64_MAX;
        TrainingRun run(c);
        run.advance();
        assert(run.state()==State::ready);
        c.now=0;
        run.advance();
        assert(run.result()==Result::clockFault && !c.submitted && c.stops==1);
        clean();
    }
    {
        SimulatedChannel c;
        TrainingRun run(c);
        c.delayUs=TrainingRun::stepUs;
        run.advance();
        run.advance();
        assert(run.result()==Result::timeout && c.submitted==1 && c.stops==1);
        clean();
    }
    {
        SimulatedChannel c;
        TrainingRun run(c);
        run.advance();
        run.advance();
        for (unsigned i=1;i<TrainingRun::maxPolls;++i) run.advance();
        assert(run.state()==State::waiting);
        run.advance();
        assert(run.result()==Result::timeout && c.submitted==1 && c.stops==1);
        clean();
    }
    {
        SimulatedChannel c;
        TrainingRun run(c);
        run.advance();
        run.advance();
        deliver(0);
        c.now+=TrainingRun::stepUs;
        run.advance();
        assert(run.result()==Result::timeout && !run.verifiedSteps() && c.stops==1);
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
    completeRun(false,false);
    completeRun(false,true);
    completeRun(true,false);
    for (Result r : {Result::initialImage, Result::binding, Result::stale, Result::submission,
                     Result::cancelled, Result::timeout, Result::channelFault, Result::clockFault,
                     Result::readback}) {
        interrupted(r,false);
        interrupted(r,true);
    }
    runBounds();
    std::puts("PASS: simulated training channel, 24 serialized steps, deadlines, exclusive ownership and quarantine.");
}
