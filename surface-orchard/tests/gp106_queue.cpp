// SPDX-License-Identifier: MIT
// The runner and the page owners are real. Only the host test provides the
// mapper, GPU responses, clock and execution. No USERD or hardware writes.
#include "../gpu/gp106/QueueBacking.hpp"
#include "../gpu/gp106/QueueControl.hpp"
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

struct Port final : channel::QueuePort {
    const gr::Input &in;
    uint8_t userd[512]{};
    uint32_t get() const { return OSReadLittleInt32(userd,0x88); }
    uint32_t put() const { return OSReadLittleInt32(userd,0x8c); }
    void setGet(uint32_t index) { put32(userd+0x88,index); }
    void setPut(uint32_t index) { put32(userd+0x8c,index); }
    bool torn=false;
    mutable bool sawGet=false;
    unsigned sent=0,stops=0,holds=0;
    bool bound=false,badBind=false,badStop=false,badPublish=false,badRead=false,reset=false;
    mutable uint64_t time=0;
    mutable unsigned stallAtRead=0;
    uint64_t publishDelay=0;
    explicit Port(const gr::Input &input) : in(input) {}
    uint64_t monotonicUs() const override { return time; }
    void check(const channel::Binding &b) const {
        const auto &s=in.slots;
        assert(b.generation==in.generation && b.root==in.maps.training[vm::root]);
        assert(b.instance==s.instanceVram && b.userd==s.userdPoolVram+512*s.channel);
        assert(b.fifo==in.maps.fifoIOVA && b.tag==in.tag && b.runQueue==s.runQueue);
        assert(b.channel==s.channel && b.group==s.group);
        assert(bus.bytes && bus.fifo.bytes);
    }
    bool bind(const channel::Binding &b) override {
        check(b);
        assert(!bound);
        bound=true;
        return !badBind;
    }
    bool readCursor(const channel::Binding &b,unsigned offset,uint32_t &word) const override {
        check(b);
        assert(bound && (offset==0x88 || offset==0x8c));
        if (stallAtRead && !--stallAtRead) time+=TrainingRun::stepUs;
        word=OSReadLittleInt32(userd,offset);
        if (torn && sawGet && offset==0x8c) ++word;
        sawGet=offset==0x88;
        return !badRead;
    }
    bool publish(const channel::Binding &b,unsigned offset,uint32_t before,uint32_t after,
                 SubmissionWindow window) override {
        check(b);
        assert(bound && offset==0x8c && get()==before && put()==before && sent<steps);
        assert(before==(sent ? sent+1 : 0) && after==sent+2);
        assert(!OSReadLittleInt32(bus.deviceBytes(),completion+rowStride*sent));
        time+=publishDelay;
        if (!window.open(time)) return false;
        put32(userd+offset,after);
        ++sent;
        return !badPublish;
    }
    void fetch() {
        assert(bound && get()<put());
        auto ring=bus.fifo.deviceBytes();
        for (unsigned index=get();index<put();++index) {
            const unsigned offset=index*8;
            FifoEntry entry{};
            if (!index) {
                const uint64_t va=channel::fifoVA+channel::bindOffset;
                entry={static_cast<uint32_t>(va),static_cast<uint32_t>((va>>32)|(2<<10))};
                assert(OSReadLittleInt32(ring,channel::bindOffset)==method(0,1));
                assert(OSReadLittleInt32(ring,channel::bindOffset+4)==0xc1c0);
            } else assert(fifoEntry(vm::arena,index-1,entry));
            assert(OSReadLittleInt32(ring,offset)==entry.lo && OSReadLittleInt32(ring,offset+4)==entry.hi);
            setGet(index+1);
        }
    }
    bool stopAndInvalidate(const channel::Binding &b) override {
        check(b);
        assert(bound && ++stops==1);
        if (badStop) return false;
        bound=false;
        return true;
    }
    void quarantine(const channel::Binding &b) override {
        check(b);
        assert(++holds==1);
    }
    bool independentlyReset(const channel::Binding &b) const override {
        check(b);
        return holds && reset;
    }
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
        put32(device+completion+index*rowStride,in.tag+index+1);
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
        Port port(in);
        channel::QueueControl owner(queue,port);
        TrainingRun run(owner);
        run.advance();
        assert(run.state()==TrainingState::ready && owner.healthy(in.maps.training[vm::root]));
        assert(queue.discard()==kIOReturnBusy);
        channel::QueueControl other(queue,port);
        TrainingRun duplicate(other);
        duplicate.advance();
        assert(duplicate.result()==TrainingRun::Result::busy && !port.stops);
        for (unsigned i=0;i<steps;++i) {
            run.advance();
            assert(run.state()==TrainingState::waiting && port.sent==i+1);
            if (i%2) port.reply(i); // completion visible before cached GET
            run.advance();
            assert(run.state()==TrainingState::waiting && run.verifiedSteps()==i);
            port.fetch();
            if (!(i%2)) {
                run.advance();
                assert(run.state()==TrainingState::waiting && run.verifiedSteps()==i);
                port.reply(i);
            }
            run.advance();
            assert(run.verifiedSteps()==i+1);
        }
        assert(run.passed() && !port.bound && port.stops==1 && !queue.backing());
        assert(port.get()==25 && port.put()==25);
        assert(bus.releases==1 && bus.fifo.releases==1);
        for (auto byte:base.userd) assert(!byte);
        assert(queue.discard()==kIOReturnSuccess && bus.fifo.releases==1);
        ++runs;
        clean();
    }

    void corrupt(unsigned offset,bool fifo,bool afterBind) {
        bus.buffered=bus.fifo.buffered=true;
        QueueBacking queue;
        auto in=stage(queue);
        Port port(in);
        channel::QueueControl owner(queue,port);
        TrainingRun run(owner);
        if (afterBind) run.advance();
        (fifo ? bus.fifo.deviceBytes() : bus.deviceBytes())[offset]^=0x10;
        run.advance();
        const auto expected=!fifo ? TrainingRun::Result::initialImage :
            (afterBind ? TrainingRun::Result::submission : TrainingRun::Result::binding);
        assert(run.result()==expected && !run.passed() && !port.sent && !port.bound);
        assert(queue.discard()==kIOReturnSuccess);
        ++faults;
        clean();
    }

    enum Fault { DirtyGet, DirtyPut, Torn, Bind, Read, LostSubmit, LostSubmitAndStop,
                 WrongPut, Ahead, Backwards, NoGet, NoRelease, Entry, Duplicate,
                 Abort, Stop, RingCleanup, MemoryCleanup, Abandon, FaultCount };
    void testControl(Fault f) {
        using Result=TrainingRun::Result;
        using Release=TrainingRun::Release;
        QueueBacking queue;
        const auto in=stage(queue);
        Port port(in);
        channel::QueueControl owner(queue,port);
        port.badBind=f==Bind;
        port.badRead=f==Read;
        port.badStop=f==Stop || f==LostSubmitAndStop;
        port.badPublish=f==LostSubmit || f==LostSubmitAndStop;
        if (f==DirtyGet) port.setGet(1);
        if (f==DirtyPut) port.setPut(1);
        port.torn=f==Torn;
        {
            TrainingRun run(owner);
            run.advance();
            Result expected=Result::binding;
            if (f>Read) {
                assert(run.state()==TrainingState::ready);
                if (f==Entry) {
                    FifoEntry wrong{};
                    assert(fifoEntry(vm::arena,1,wrong) && !owner.submitOne(wrong,{port.time,100}));
                    expected=Result::channelFault;
                } else expected=Result::submission;
                run.advance();
                if (f>LostSubmitAndStop && f!=Entry) {
                    assert(run.state()==TrainingState::waiting && port.sent==1);
                    assert(queue.discard()==kIOReturnBusy && !owner.claimFreshBacking());
                    assert(owner.backing().discard()==kIOReturnBusy && !bus.releases);
                    assert(owner.releaseBacking()==kIOReturnNotReady);
                    expected=Result::channelFault;
                    switch (f) {
                    case WrongPut: port.setPut(1); break;
                    case Ahead: port.setGet(3); break;
                    case Backwards:
                        port.setGet(1);
                        run.advance();
                        assert(run.state()==TrainingState::waiting);
                        port.setGet(0);
                        break;
                    case NoGet:
                        port.reply(0);
                        for (unsigned i=1;i<TrainingRun::maxPolls;++i) run.advance();
                        assert(!run.verifiedSteps() && run.state()==TrainingState::waiting);
                        expected=Result::timeout;
                        break;
                    case NoRelease:
                        port.fetch();
                        run.advance();
                        assert(!run.verifiedSteps() && run.state()==TrainingState::waiting);
                        port.time+=TrainingRun::stepUs;
                        expected=Result::timeout;
                        break;
                    case Duplicate: {
                        port.fetch();
                        FifoEntry second{};
                        assert(fifoEntry(vm::arena,1,second) && !owner.submitOne(second,{port.time,100}));
                        break;
                    }
                    case Abandon: break;
                    default:
                        bus.fifo.failComplete=f==RingCleanup;
                        bus.failDetach=f==MemoryCleanup;
                        run.cancel();
                        expected=Result::cancelled;
                        break;
                    }
                    if (f!=Abandon) run.advance();
                }
            }
            assert(!run.passed() && !run.verifiedSteps() && port.sent<=1);
            if (f!=Abandon) {
                assert(run.result()==expected && port.stops==1);
                const auto release=port.badStop ? Release::quarantined :
                    f==RingCleanup || f==MemoryCleanup ? Release::mappingFailed : Release::released;
                assert(run.release()==release);
                run.advance();
                run.cancel();
                assert(port.stops==1 && port.sent<=1);
            }
        }
        if (port.badStop || f==Abandon) {
            assert(port.holds==1 && port.bound && !bus.releases && !bus.fifo.releases);
            assert(queue.discard()==kIOReturnBusy && owner.releaseAfterReset()==kIOReturnNotReady);
            assert(owner.backing().discard()==kIOReturnBusy && !bus.releases);
            port.reset=true; // external recovery in this host fixture only
            port.bound=false;
            assert(owner.releaseAfterReset()==kIOReturnSuccess);
        } else assert(!port.holds);
        assert(bus.releases==1 && bus.fifo.releases==1 && !owner.claimFreshBacking());
        assert(owner.releaseAfterReset()==kIOReturnNotReady);
        ++faults;
        clean();
    }

    void testFailures() {
        // At the overall deadline the time left can be shorter than a step.
        // Delay each of the three GET observations and the last PUT guard.
        for (unsigned stall : {1u,4u,7u,0u}) {
            QueueBacking queue;
            const auto in=stage(queue);
            Port port(in);
            channel::QueueControl owner(queue,port);
            TrainingRun run(owner);
            run.advance();
            assert(run.state()==TrainingState::ready);
            port.time=TrainingRun::totalUs-1;
            port.stallAtRead=stall;
            if (!stall) port.publishDelay=1;
            run.advance();
            assert(run.result()==TrainingRun::Result::timeout && !port.sent && !port.put());
            assert(port.stops==1 && run.release()==TrainingRun::Release::released);
            ++faults;
            clean();
        }
        {
            QueueBacking queue;
            const auto in=stage(queue);
            Port port(in);
            channel::QueueControl owner(queue,port);
            assert(owner.claimFreshBacking());
            assert(owner.backing().checkInitialImage()==kIOReturnSuccess);
            assert(owner.quiesceAndUnbind() && !owner.bindVerifiedContext(owner.backing().rootIOVA()));
            assert(!port.bound && owner.releaseBacking()==kIOReturnSuccess);
            ++faults;
            clean();
        }
        for (unsigned i=0;i<FaultCount;++i) testControl(static_cast<Fault>(i));
        {
            QueueBacking queue;
            const auto in=stage(queue);
            Port port(in);
            channel::QueueControl old(queue,port);
            assert(queue.discard()==kIOReturnSuccess);
            clean();
            stage(queue); // same addresses, tag and device generation, new allocation
            assert(!old.claimFreshBacking() && !port.bound);
            assert(queue.discard()==kIOReturnSuccess);
            ++faults;
            clean();
        }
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
            for (unsigned after=0;after<2;++after) {
                QueueBacking queue;
                auto in=stage(queue);
                Port port(in);
                channel::QueueControl owner(queue,port);
                TrainingRun run(owner);
                if (after) run.advance();
                if (i==vm::pages) q.shiftSegment=0;
                else bus.shiftSegment=int(i);
                run.advance();
                assert(!run.passed() && !port.sent && run.state()==TrainingRun::State::finished);
                assert(run.release()==TrainingRun::Release::released);
                ++faults;
                clean();
            }
        }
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
