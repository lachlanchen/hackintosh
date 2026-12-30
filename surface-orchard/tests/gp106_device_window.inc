// SPDX-License-Identifier: MIT
// Device side only: observe physical writes in the same pinned pages that
// the uploader used. Do not supply a permission, snapshot or command list.
constexpr unsigned deviceCases=27;
void Vram::execute() {
    const auto commit=reg(0x2274);
    auto &control=slot[3];
    auto &preempt=reg(0x2634);
    auto &schedule=reg(pf::status(route));
    if (pending) {
        if (!--pending) {
            schedule=0;
            preempt&=~pf::pending;
        }
        return;
    }
    switch (stage) {
    case 0:
        if (!slot[2]) return;
        assert(slot[2]==(0x80000000|(instance>>12)) && !control);
        break;
    case 1:
        if (!(control&pf::enable)) return;
        assert(slot[2] && !(control&1));
        fixture::drainChannel(control);
        break;
    case 2:
        if (denied==4 && reg(0x2270)) {
            assert(!commit);
            reg(0x40060c)=1;
            return;
        }
        if (!commit) return;
        assert(commit==((route<<20)|2) && reg(0x2270)==(list>>12) && (control&1));
        schedule=pf::pending;
        pending=240;
        break;
    case 3:
        if (!(control&pf::disable)) return;
        assert(control&1);
        fixture::drainChannel(control);
        break;
    case 4:
        if (!preempt) return;
        assert(preempt==0x01000001 && !(control&1));
        preempt|=pf::pending;
        pending=240;
        break;
    case 5:
        if (commit&2) return;
        assert(commit==(route<<20) && reg(0x2270)==(list>>12));
        schedule=pf::pending;
        pending=240;
        break;
    case 6:
        if (slot[2]) return;
        assert(!control && !(schedule&pf::pending));
        break;
    default:
        assert(!slot[2] && !control);
        return;
    }
    ++stage;
    ++commands;
}

template<class Worker>
static void checkDevice(Trial<> &t,Queued &q,const graph::Input &in,unsigned fault,
                        const uint8_t *data,const uint8_t *ring) {
    using Phase=typename Worker::State;
    using Run=orchard::pascal::TrainingRun;
    namespace status=orchard::pascal::copy::status;
    auto &bus=fixture::bus;
    orchard::pascal::route::Routes routes{};
    assert(orchard::pascal::route::decode(model.a,model.b,routes));
    const auto &gr=routes.graphics;
    assert(gr.queueMask && !(gr.queueMask&(gr.queueMask-1)) && !(gr.queueMask&1) && gr.list);
    auto &dma=ap.dma[status::dma(__builtin_ctz(gr.queueMask))%4096/4];
    auto &engine=reg(status::engine(gr.number));
    reg(0x200)=status::pathMask|0x1000;
    reg(0x204)=gr.queueMask;
    ap.route=gr.list;
    ap.scheduling=true;
    trainingtest::Port port(in);
    auto run=std::make_unique<Worker>(q);
    auto checkIsolation=[&] {
        assert(t.host.isolated && !run->passed() && run->state()==Phase::isolated &&
               !bus.releases && !bus.fifo.releases && !bus.boot.releases);
        const auto writes=ap.commands,ops=ap.ops;
        assert(!run->step() && !run->cancel() && !run->begin(backing) && !run->releaseAfterReset());
        assert(writes==ap.commands && ops==ap.ops);
        t.host.resetDevice=true;
        assert(run->releaseAfterReset() && !run->passed() && run->state()==Phase::reset &&
               bus.releases==1 && bus.fifo.releases==1 && !bus.boot.releases);
        assert(!run->releaseAfterReset());
    };
    assert(!run->step() && !run->cancel() && !run->releaseAfterReset() && !run->passed());
    switch (fault) {
    case 1: reg(0x204)=1; break;
    case 2: reg(0x200)&=~0x20u; break;
    case 3: dma=0x2001; break;
    case 4: engine=0x80002001; break;
    case 5: ap.slot[3]=1u<<28; break;
    case 6: ap.denied=1+unsigned(UploadSync::drain); break;
    case 7: ap.flip(ap.list+4095); break;
    case 8: ap.flip(ap.list); break;
    case 26: ap.denied=4; break;
    case 27: engine=0x3001; break;
    }
    if ((fault && fault<=6) || fault==27) {
        assert(!run->begin(backing) && !ap.commands);
        return checkIsolation();
    }
    if (fault==26) {
        assert(!run->begin(backing) && ap.commands==2 && !reg(0x2274) &&
               reg(0x2270)==(ap.list>>12) && !ap.inflight);
        return checkIsolation();
    }
    assert(run->begin(backing) && !run->begin(backing));
    if (fault==7 || fault==8) {
        assert(!run->passed() && run->result()==Run::Result::binding && !ap.commands &&
               run->state()==Phase::retired && !ap.active && ap.finishes==2);
        return;
    }
    assert(run->state()==Phase::running && ap.commands==3 && ap.active && !ap.pending);
    port.userd=reinterpret_cast<uint8_t *>(ap.window)+(ap.userd-ap.active);
    port.bound=true;
    assert(!port.put() && !port.get() && !ap.inflight);
    if (fault==9) {
        ap.denied=1+unsigned(UploadSync::visibility);
        assert(!run->step() && !port.put() && ap.commands==3);
        return checkIsolation();
    }
    for (unsigned i=0;i<orchard::pascal::steps;++i) {
        assert(bus.bytes==data && bus.fifo.bytes==ring && !bus.releases && !bus.fifo.releases);
        assert(run->step() && ap.inflight==i+1 && port.put()==i+2 && port.get()==(i ? i+1 : 0));
        port.sent=ap.inflight;
        // The routed engine and physical PBDMA may be busy in our own
        // context. An unrelated non-member is not a second run queue.
        engine=0x80003001;
        dma=0xe001|(0x1001u<<16);
        ap.dma[0x80/4]=0x2002;
        assert(run->step() && run->verifiedSteps()==i);
        port.fetch();
        assert(run->step() && run->verifiedSteps()==i);
        port.reply(i);
        dma=engine=0;
        reg(0x2100)=1u<<30;
        switch (fault) {
        case 10: dma=0x2002; break;
        case 11: dma=0xe001|(2u<<16); break;
        case 12: reg(0x204)=1; break;
        case 13: reg(0x2100)|=1; break;
        case 14: reg(0x259c)=1; break;
        case 15: reg(0x25a0)=1; break;
        case 16: reg(0x400100)=1; break;
        case 17: engine=0x40002001; break;
        case 18: ++t.host.fe[0xb00/4]; break;
        case 19: ap.slot[2]^=1; break;
        case 20: ap.slot[3]^=1; break;
        case 21: dma=0x4000; break;
        case 22: t.host.decline=t.host.matches+2; break;
        case 23: ap.denied=1+unsigned(UploadSync::invalidate); break;
        case 24: assert(run->cancel() && run->result()==Run::Result::cancelled); break;
        case 25: t.host.d.time+=Run::stepUs; break;
        }
        if (fault && fault<=22) {
            assert(!run->step() && !run->verifiedSteps() && ap.commands==3 && ap.inflight==1);
            return checkIsolation();
        }
        if (fault==23) {
            assert(!run->cancel() && ap.commands==7 && !ap.active);
            return checkIsolation();
        }
        if (fault==24) break;
        assert(run->step());
        if (fault==25) {
            assert(run->result()==Run::Result::timeout);
            break;
        }
        assert(run->verifiedSteps()==i+1);
    }
    assert(run->state()==Phase::retired && run->passed()==!fault && ap.commands==7 &&
           !ap.pending && !ap.active && !ap.control[ap.index] && ap.finishes==2 &&
           bus.releases==1 && bus.fifo.releases==1 && !bus.boot.releases);
    t.host.service=t.host.d.events=false;
    auto a=unload;
    a.issuedUs=t.host.d.time+1;
    assert(t.engine.unload(backing,a) && t.through(State::unloaded));
}
