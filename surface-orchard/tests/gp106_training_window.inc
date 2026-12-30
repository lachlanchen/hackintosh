// SPDX-License-Identifier: MIT
// Reuse the scheduler's RAM and response models after an independent
// firmware placement, graphics-context save and DMA handoff.
#include "../gpu/gp106/TrainingWindow.hpp"
#include "../gpu/gp106/UserdWindow.hpp"
#include "../gpu/gp106/FifoPort.hpp"
#include <cmath>

namespace trainingtest {
using namespace orchard::pascal;
using fixture::bus;
using channel::QueueBacking;
using channel::Action;
#include "gp106_queue_ports.inc"
#ifndef ORCHARD_DEVICE_WINDOW
#include "gp106_registers.inc"
#ifdef ORCHARD_UPLOAD_PORT
#include "gp106_pinned.inc"
#else
#include "gp106_window.inc"
#endif
#endif
}

namespace windowtest {
#ifdef ORCHARD_RESIDENT_WINDOW
static void checkContext() {
    namespace r=chan::resident;
    constexpr unsigned cid=41,group=88;
    for (unsigned n=0;n<4096;++n) {
        for (auto type : {0u,0x1000u}) {
            const auto id=type|n;
            const bool expected=n==(type ? group : cid);
            assert(r::context(0x80002000|id,cid,group)==expected);
            assert(r::context(0x0000c000|id,cid,group)==expected);
            assert(r::context(0x0000a000|(id<<16),cid,group)==expected);
            assert(r::context(0x0000e000|id|((0x1000|group)<<16),cid,group)==expected);
            assert(r::context(0x0000e000|cid|(id<<16),cid,group)==expected);
            assert(!r::context(0x40002000|id,cid,group));
        }
    }
    assert(r::context(0,cid,group) && !r::context(0x80000000,cid,group));
    assert(!r::context(0x4000,cid,group) && !r::context(0x6000,cid,group));
    assert(!r::context(0x8000,cid,group) && !r::context(0,4096,group));
    assert(!r::context(0,cid,4096) && !r::context(0xbad02029,cid,group));
}
#endif
#ifdef ORCHARD_DEVICE_WINDOW
#include "gp106_device_window.inc"
#endif
static void verifyTrainingWindow(const Components &c) {
    using Worker=TrainingWindow<Bus>;
#ifndef ORCHARD_DEVICE_WINDOW
    using Phase=Worker::State;
    using Run=orchard::pascal::TrainingRun;
    constexpr unsigned count=orchard::pascal::steps;
#endif
    auto &bus=fixture::bus;
    const frame::Grant usable{1,5,{high,64*1024*1024-sizeof(Mirror)},64,1,1,0};
#ifdef ORCHARD_UPLOAD_WINDOW
    constexpr unsigned trials=uploadCases;
#else
    constexpr unsigned trials=14;
#endif
#ifdef ORCHARD_DEVICE_WINDOW
    constexpr unsigned swaps=0;
#elif defined(ORCHARD_UPLOAD_PORT)
    constexpr unsigned swaps=9;
#else
    constexpr unsigned swaps=0;
#endif
#ifdef ORCHARD_RESIDENT_WINDOW
    checkContext();
#ifdef ORCHARD_DEVICE_WINDOW
    constexpr unsigned incidents=deviceCases;
#else
    constexpr unsigned incidents=14;
#endif
#else
    constexpr unsigned incidents=0;
#endif
    for (unsigned trial=0;trial<trials+swaps+incidents;++trial) {
        const unsigned fault=trial<trials ? trial : 0;
        Trial<> t(c);
        FirmwarePin pin(t.image);
        t.host.pinned=pin.view;
        const auto q=std::make_unique<Queued>(t.driver,t.host);
        assert(q->reserve(backing,stepTag));
        auto *data=bus.bytes,*fifo=bus.fifo.bytes;
        assert(t.run(c,true));
        txn={};
        std::memset(&model,0,sizeof(model));
        resetPages();
        assert(runGraphics(*q,GrFault::none,true));
        const auto *arena=t.driver.space().channelArena();
        const auto *in=q->channel();
        assert(in && arena && arena->contains(usable,*in));
        static chan::Image base;
        static graph::Overlay overlay;
        std::vector<uint8_t> scratch(in->reservation.bytes);
        assert(graph::compose(*in,base,overlay,scratch.data(),scratch.size()));
        assert(q->compose(backing) && !q->channel());
#ifdef ORCHARD_UPLOAD_WINDOW
        if (!transferTest(t,*q,*in,base,overlay,scratch,fault)) {
            assert(fault);
            continue;
        }
        assert(!fault);
#endif
#ifndef ORCHARD_UPLOAD_PORT
        if (!fault) trainingtest::checkWindows(*arena,usable,*in);
#endif
#ifdef ORCHARD_DEVICE_WINDOW
        checkDevice<Worker>(t,*q,*in,trial ? trial-trials+1 : 0,data,fifo);
#else
        trainingtest::driven=fault;
#ifdef ORCHARD_UPLOAD_PORT
        orchard::pascal::route::Routes routes{};
        assert(orchard::pascal::route::decode(model.a,model.b,routes));
        trainingtest::driven=routes.graphics.list;
#endif
        trainingtest::Port port(*in);
        trainingtest::Device modelFifo(*arena,usable,base,port);
#ifdef ORCHARD_UPLOAD_WINDOW
        modelFifo.readback=ap.at(ap.list);
#endif
        trainingtest::Registers registers(modelFifo);
        trainingtest::WindowRam ram(port,usable);
#ifdef ORCHARD_UPLOAD_PORT
        const unsigned swap=trial>=trials && trial<trials+swaps ? trial-trials+1 : 0;
        if (swap<=2) ram.fault=swap;
        else registers.fault=34+swap;
#endif
        chan::UserdWindow window(ram,*arena,usable,*in);
        auto driver=std::make_unique<Worker>(*q,window,registers);
        auto &run=*driver;
        assert(!run.step() && !run.cancel() && !run.releaseAfterReset() && !run.passed());
#ifdef ORCHARD_UPLOAD_PORT
        if (swap) {
            assert(run.begin(backing) && run.state()==Phase::retired &&
                   run.result()==Run::Result::binding && !run.passed());
            assert(!modelFifo.writes && !modelFifo.samples && !port.bound &&
                   port.stops==1 && !ap.active && !ap.control[ap.index] &&
                   ram.switches==(swap<=2 ? 0u : 2u));
            continue;
        }
#endif
        assert(run.begin(backing) && run.state()==Phase::running && !run.begin(backing));
        assert(port.bound && !port.put() && !q->retire(backing));
        Worker other(*q,window,registers);
        assert(!other.begin(backing) && !other.step() && !other.passed());
#ifdef ORCHARD_RESIDENT_WINDOW
        if (trial>=trials+swaps) {
            assert(run.step() && ram.drains==1 && port.put()==2 && !port.get());
            port.sent=ram.drains;
            port.fetch();
            port.reply(0);
            // Progress and the response agree, but the GPU has lost the
            // channel. No second request or teardown through stale MMIO.
            switch (trial-trials-swaps) {
            case 0: reg(0x2100)|=1; break;
            case 1: reg(0x259c)=1; break;
            case 2: reg(0x25a0)=1; break;
            case 3: reg(0x2640)|=0x40000000; break;
            case 4: reg(0x2640)^=1; break;
            case 5: reg(0x2640)|=0xc000|(7u<<16); break;
            case 6: reg(0x400100)=1; break;
            case 7: ++t.host.fe[0xb00/4]; break;
            case 8: ap.slot[registers.index]^=1; break;
            case 9: ap.slot[registers.index+1]^=1; break;
            case 10: reg(0x200)=0; break;
            case 11: reg(0x2634)=1<<20; break;
            case 12: reg(0x2284+8*routes.graphics.list)=1<<20; break;
            case 13: reg(0x2640)=0xdead2001; break;
            }
            assert(!run.step() && run.state()==Phase::isolated && !run.passed() &&
                   !run.verifiedSteps() && !bus.releases && !bus.fifo.releases &&
                   port.holds==1 && !port.stops && ram.drains==1 && port.put()==2);
            assert(!run.step() && !run.cancel() && !run.releaseAfterReset());
            port.reset=true;
            assert(run.releaseAfterReset() && !run.passed() && run.state()==Phase::reset);
            continue;
        }
#endif
        for (unsigned i=0;i<count;++i) {
            assert(bus.bytes==data && bus.fifo.bytes==fifo && !bus.releases && !bus.fifo.releases);
            assert(run.step() && ram.drains==i+1 && port.put()==i+2 && port.get()==(i ? i+1 : 0));
            port.sent=ram.drains;
            if (i==1 && fault) {
                switch (fault) {
                case 1: assert(run.cancel()); break;
                case 2: port.time+=Run::stepUs; break;
                case 3: bus.boot.movePage=0; break;
                case 4: bus.movePage=4; break;
                case 5: bus.fifo.movePage=0; break;
                case 6: t.host.pinned.mapper=&pin.other; break;
                case 7: t.engine.cancel(); break;
                case 8: bus.boot.bytes[5]^=1; break;
                case 9: ram.fault=25; break;
                case 10: bus.failDetach=true; break;
                case 11: IOMapper::gSystem=&pin.other; break;
                case 12: port.fetch(); port.reply(i); bus.deviceBytes()[orchard::pascal::weights]^=1; break;
                case 13: port.setGet(7); break;
                }
                if (fault==9 || fault==10) assert(!run.cancel());
                else if (fault!=1) assert(run.step()==(fault==2 || fault>=12));
                break;
            }
            if (i%2) port.reply(i);
            assert(run.step() && run.verifiedSteps()==i);
            port.fetch();
            if (!(i%2)) {
                assert(run.step() && run.verifiedSteps()==i);
                port.reply(i);
            }
            assert(run.step() && run.verifiedSteps()==i+1);
        }
        assert(!run.step() && !run.cancel() && !run.begin(backing) && !run.releaseAfterReset());
        assert(run.passed()==!fault && run.verifiedSteps()==(fault ? 1u : count));
        assert(ram.drains==(fault ? 2u : count) && bus.bufferRequests==1 && bus.fifo.bufferRequests==1);
        const bool isolated=fault>=3 && fault<=11;
        if (isolated) {
            assert(run.state()==Phase::isolated && !t.driver.usable());
            if (fault!=10) {
                assert(port.holds==1 && !bus.releases && !bus.fifo.releases);
                port.reset=true;
                assert(run.releaseAfterReset() && !run.releaseAfterReset() && run.state()==Phase::reset);
            }
            assert(!q->retire(backing) && !run.passed());
        } else {
            assert(run.state()==Phase::retired && port.stops==1 && !port.bound && !port.holds);
            if (fault==1) assert(run.result()==Run::Result::cancelled);
            if (fault==2) assert(run.result()==Run::Result::timeout);
            if (fault==12) assert(run.result()==Run::Result::readback);
            if (fault==13) assert(run.result()==Run::Result::channelFault);
            assert(modelFifo.writes==7 && modelFifo.waits==3 && modelFifo.samples==12);
            ram.compare();
            assert(ram.switches==2 && !ram.control[trainingtest::WindowRam::reg]);
            t.host.service=t.host.d.events=false;
            auto a=unload;
            a.issuedUs=t.host.d.time+1;
            assert(t.engine.unload(backing,a) && t.through(State::unloaded));
        }
        assert(bus.releases==1 && bus.fifo.releases==1 && !bus.boot.releases);
#endif
    }
#ifdef ORCHARD_DEVICE_WINDOW
    std::printf("Device queues: %u transitions, %u upload refusals, 24 host responses. No GPU submission.\n",
                incidents,trials-1);
#elif defined(ORCHARD_UPLOAD_WINDOW)
    if (swaps) std::printf("Pinned ports: %u swapped views and changed lists refused before FIFO writes. Host only.\n",swaps);
    if (incidents) std::printf("Resident queue: %u faults after fetch isolated despite a correct reply. Host only.\n",incidents);
    std::printf("Upload: %u refusals, full PRAMIN comparison before 24 host responses. No GPU execution.\n",
                trials-1);
#else
    std::puts("Scheduled GP106: 24 host responses, 13 interruptions, unchanged queue through retirement. No GPU execution.");
#endif
}
}
