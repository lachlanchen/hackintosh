// SPDX-License-Identifier: MIT
// The runner and the page owners are real. Only the host test provides the
// mapper, GPU responses, clock and execution. No USERD or hardware writes.
#include "../gpu/gp106/QueueBacking.hpp"
#include "../gpu/gp106/TrainingRun.hpp"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <cstring>

using namespace orchard::pascal;
using fixture::bus;
namespace {
using channel::QueueBacking;
using TrainingState = TrainingRun::State;
static unsigned faults=0, runs=0;

void clean() {
    for (const fixture::Mapping *m : {static_cast<fixture::Mapping *>(&bus),&bus.fifo}) {
        assert(!m->commands && !m->bytes && !m->shadow && !m->allocations && m->detaches==m->releases);
    }
    bus={};
}

struct MockChannel final : TrainingChannel {
    QueueBacking &owner;
    uint32_t tag;
    bool acquired=false,bound=false;
    unsigned sent=0;
    uint64_t time=0;
    MockChannel(QueueBacking &queue,uint32_t base) : owner(queue),tag(base) {}
    uint64_t monotonicUs() const override { return time; }
    TrainingMemory &backing() override { assert(owner.backing()); return *owner.backing(); }
    bool claimFreshBacking() override {
        if (acquired) return false;
        acquired=true;
        return true;
    }
    bool bindVerifiedContext(uint64_t root) override {
        assert(acquired && !bound);
        bound=true;
        return owner.checkQueue(root)==kIOReturnSuccess;
    }
    bool healthy(uint64_t root) const override {
        return bound && owner.backing() && owner.backing()->rootIOVA()==root;
    }
    bool submitOne(FifoEntry entry) override {
        assert(bound && sent<steps);
        if (owner.checkQueue(backing().rootIOVA())!=kIOReturnSuccess) return false;
        auto p=bus.fifo.deviceBytes()+8*(sent+1);
        assert(OSReadLittleInt32(p,0)==entry.lo && OSReadLittleInt32(p,4)==entry.hi);
        ++sent;
        return true;
    }
    bool quiesceAndUnbind() override {
        assert(bound && bus.bytes && bus.fifo.bytes);
        bound=false;
        return true;
    }
    void quarantine() override { assert(false); }
    void reply(unsigned index) {
        assert(bound && sent==index+1);
        auto *device=bus.deviceBytes();
        for (unsigned i=0;i<32;++i) {
            float w,y;
            std::memcpy(&w,device+weights+4*i,4);
            std::memcpy(&y,device+labels+4*i,4);
            w=std::fma(y-w,0.25f,w);
            std::memcpy(device+weights+4*i,&w,4);
        }
        put32(device+completion+index*rowStride,tag+index+1);
        if (bus.buffered) assert(!OSReadLittleInt32(bus.bytes,completion+index*rowStride));
        time+=100;
    }
};

struct Scene {
    gr::Input sample;
    channel::Image &base;
    gr::Overlay &layout;
    uint8_t *workspace;
    size_t length;
    IOMapper mapper{};

    gr::Input stage(QueueBacking &queue) {
        auto input=sample;
        input.maps={};
        IOReturn cleanup=-1;
        assert(queue.prepare(mapper,input,base,layout,workspace,length,cleanup)==kIOReturnSuccess);
        assert(cleanup==kIOReturnSuccess && queue.backing() && !queue.backing()->rootIOVA());
        assert(bus.mapper==&mapper && bus.fifo.mapper==&mapper && bus.walks==2 && bus.fifo.walks==1);
        assert(bus.writes==2 && bus.fifo.writes==1 && bus.allocations==1 && bus.fifo.allocations==1);
        assert(!std::memcmp(bus.fifo.deviceBytes(),base.fifo,page));
        for (unsigned i=0;i<vm::pages;++i) {
            assert(input.maps.training[i]==bus.first+2*i*page);
            auto expect=i==vm::pd0 ? layout.pd0 : base.training+i*page;
            assert(!std::memcmp(bus.deviceBytes()+i*page,expect,page));
        }
        assert(input.maps.fifoIOVA==bus.fifo.first);
        assert(gr::inspect(input,base,layout,workspace,length));
        assert(queue.checkQueue(input.maps.training[vm::root])==kIOReturnNotReady);
        assert(queue.prepare(mapper,input,base,layout,workspace,length,cleanup)==kIOReturnBusy);
        return input;
    }

    void reject(bool cleanupFails=false) {
        QueueBacking queue;
        auto in=sample;
        in.maps={};
        IOReturn cleanup=-1;
        assert(queue.prepare(mapper,in,base,layout,workspace,length,cleanup)!=kIOReturnSuccess);
        assert(cleanupFails==(cleanup!=kIOReturnSuccess));
        assert(!queue.backing() && !in.maps.fifoIOVA);
        for (uint64_t address:in.maps.training) assert(!address);
        if (cleanupFails)
            assert(queue.prepare(mapper,in,base,layout,workspace,length,cleanup)==kIOReturnNotReady);
        ++faults;
        clean();
    }

    void exercise() {
        QueueBacking queue;
        auto in=stage(queue);
        MockChannel owner(queue,in.tag);
        TrainingRun run(owner);
        run.advance();
        assert(run.state()==TrainingState::ready && owner.healthy(in.maps.training[vm::root]));
        for (unsigned i=0;i<steps;++i) {
            run.advance();
            assert(run.state()==TrainingState::waiting && owner.sent==i+1);
            run.advance();
            assert(run.state()==TrainingState::waiting && run.verifiedSteps()==i);
            owner.reply(i);
            run.advance();
            assert(run.verifiedSteps()==i+1);
        }
        assert(run.passed() && !owner.bound && !queue.backing());
        assert(bus.releases==1 && !bus.fifo.releases);
        for (auto byte:base.userd) assert(!byte);
        assert(queue.discard()==kIOReturnSuccess && bus.fifo.releases==1);
        ++runs;
        clean();
    }

    void corrupt(unsigned offset,bool fifo,bool afterBind) {
        bus.buffered=bus.fifo.buffered=true;
        QueueBacking queue;
        auto in=stage(queue);
        MockChannel owner(queue,in.tag);
        TrainingRun run(owner);
        if (afterBind) run.advance();
        (fifo ? bus.fifo.deviceBytes() : bus.deviceBytes())[offset]^=0x10;
        run.advance();
        const auto expected=!fifo ? TrainingRun::Result::initialImage :
            (afterBind ? TrainingRun::Result::submission : TrainingRun::Result::binding);
        assert(run.result()==expected && !run.passed() && !owner.sent && !owner.bound);
        assert(queue.discard()==kIOReturnSuccess);
        ++faults;
        clean();
    }

    void testFailures() {
        for (unsigned i=0;i<vm::pages;++i) {
            bus.fifo.first=bus.first+i*2*page;
            reject();
            bus.shiftSegment=int(i);
            reject();
            corrupt(i*page+123,false,false);
        }
        for (unsigned i:{0u,7u,8u,24*8+7u,channel::bindOffset,channel::bindOffset+4,page-1}) {
            corrupt(i,true,false);
            corrupt(i,true,true);
        }
        for (auto address : {0ull,1ull,1ull<<vm::dmaBits}) {
            bus.fifo.first=address;
            reject();
        }
        auto &q=bus.fifo;
        q.failBuffer=true; reject();
        q.failCommand=true; reject();
        q.failAttach=true; reject();
        q.badSegment=0; reject();
        q.failReference=true; reject();
        q.failPublish=true; reject();
        q.failRead=1; reject();
        q.changeRead=1; reject();
        bus.failWrite=2; reject();
        bus.failRead=1; reject();
        bus.changeRead=1; reject();
        q.failRead=1; q.failComplete=true; reject(true);
        bus.failWrite=2; q.failDetach=true; reject(true);
        q.failPublish=true; bus.failComplete=true; reject(true);

        for (unsigned i=0;i<vm::pages+1;++i) {
            QueueBacking queue;
            auto in=sample;
            in.maps={};
            if (i==vm::pages) in.maps.fifoIOVA=page;
            else in.maps.training[i]=page;
            IOReturn cleanup=-1;
            assert(queue.prepare(mapper,in,base,layout,workspace,length,cleanup)==kIOReturnBadArgument);
            assert(!bus.commands && !q.commands && !queue.backing());
            ++faults;
        }
        for (unsigned i=0;i<2;++i) {
            QueueBacking queue;
            auto in=stage(queue);
            auto memory=queue.backing();
            assert(memory->checkInitialImage()==kIOReturnSuccess);
            if (i) q.failRead=q.reads+1;
            assert(queue.checkQueue(in.maps.training[vm::root]+(i ? 0 : page))==kIOReturnIOError);
            assert(!memory->rootIOVA() && !queue.backing());
            assert(queue.discard()==kIOReturnSuccess);
            ++faults;
            clean();
        }
    }
};
}

void stagedQueue(gr::Input input,channel::Image &base,gr::Overlay &layout,
                 uint8_t *workspace,size_t length,bool stress) {
    Scene scene{input,base,layout,workspace,length};
    if (stress) scene.testFailures();
    for (unsigned mode=0;mode<4;++mode) {
        bus.buffered=mode&1;
        bus.fifo.buffered=mode&2;
        bus.fifo.first=(1ULL<<vm::dmaBits)-page;
        scene.exercise();
    }
    if (runs==32)
        std::printf("GP106 queue: %u simulated runs x %u steps, %u faults rejected. No GPU execution.\n",
                    runs,steps,faults);
}
