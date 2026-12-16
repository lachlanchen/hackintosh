// SPDX-License-Identifier: MIT
// The runner and the page owners are real. Only the host test provides the
// mapper, GPU responses, clock and execution. USERD is private host RAM.
#include "../gpu/gp106/QueueBacking.hpp"
#include "../gpu/gp106/QueueControl.hpp"
#include "../gpu/gp106/UserdPort.hpp"
#include "../gpu/gp106/Runlist.hpp"
#include "../gpu/gp106/ScheduledEngine.hpp"
#include "../gpu/gp106/FifoPort.hpp"
#include "../gpu/gp106/UserdWindow.hpp"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <cstring>

using namespace orchard::pascal;
using fixture::bus;
#ifdef ORCHARD_GR_ORACLE
extern "C" void reference_runlist(uint64_t,uint32_t,uint32_t *);
extern "C" void reference_fifo(uint64_t,uint32_t,uint64_t,uint32_t,uint32_t,uint32_t *);
extern "C" void reference_window(uint64_t,uint32_t,uint32_t *);
#endif
namespace {
using channel::QueueBacking;
using channel::Action;
using TrainingState = TrainingRun::State;
static unsigned faults=0, runs=0, mappedRuns=0, mappedFaults=0;
static unsigned scheduleRuns=0,scheduleFaults=0;
static unsigned sequences=0,sequenceFaults=0;
static unsigned driven=0,driveFaults=0,registerFaults=0;

void clean() {
    for (const fixture::Mapping *m : {static_cast<fixture::Mapping *>(&bus),&bus.fifo}) {
        assert(!m->commands && !m->bytes && !m->shadow && !m->allocations && m->detaches==m->releases);
    }
    bus={};
}

struct Port final : channel::QueuePort {
    const gr::Input &in;
    alignas(512) uint32_t words[128]{};
    uint8_t *userd=reinterpret_cast<uint8_t *>(words);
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

using channel::Binding;
using channel::UserdBlock;
enum class UserdFault {
    none, acquire, missing, shifted, size, vram, generation, noTicket, dirtyGet, dirtyPut,
    drain, changedGet, changedPut, revoked, late, lateAfter, lostAfter, ambiguousStop
};

struct Schedule {
    QueueBacking &queue;
    const frame::Arena &arena;
    frame::Grant grant;
    const channel::Image &base;
    const gr::Overlay &layout;
    const uint8_t *workspace;
    size_t length;
    channel::Runlist list{queue,arena,grant};
    channel::ChannelReading sample{};
    uint32_t words[7*4]{};
    unsigned count=0;

    void prepare(const gr::Input &in) {
        gr::Reservation slot{};
        assert(arena.runlist(grant,in,slot) && slot.bytes==page);
        uint8_t snapshot[page]{};
        std::memcpy(snapshot,base.runlist,sizeof(base.runlist));
        const unsigned route=scheduleRuns%channel::fifo::lists;
        channel::RunlistReading first{grant.generation,grant.ticket,in.routing->image.ordinal+1,
                                      slot.offset,route,3,true,true};
        auto second=first;
        ++second.ordinal;
        channel::RunlistCommand command{};
        assert(list.encode(in,base,layout,workspace,length,first,second,snapshot,page,command));
        assert(command.baseWord*uint64_t(page)==slot.offset && command.idCount==((route<<20)|2));
        sample={grant.generation,grant.ticket,second.ordinal+1,11,grant.channel,grant.group,route,
                0,0,0,true,true,true,true};
#ifdef ORCHARD_GR_ORACLE
        uint32_t expected[2]{};
        reference_runlist(slot.offset,route,expected);
        assert(command.baseWord==expected[0] && command.idCount==expected[1]);
        reference_fifo(slot.offset,route,in.slots.instanceVram,grant.group,grant.channel,words);
#endif
        channel::Runlist duplicate(queue,arena,grant);
        assert(!duplicate.encode(in,base,layout,workspace,length,first,second,snapshot,page,command));
    }

    void expect(const gr::Input &in,Action action,bool closing) {
        const auto result=list.advance(in,sample,closing);
        ++sample.ordinal;
        ++sample.nowUs;
        assert(result.action==action);
        if (action==Action::online || action==Action::wait || action==Action::released) {
            assert(!result.offset && !result.mask && !result.data && !result.tail);
            return;
        }
        assert(result.offset && count<7);
#ifdef ORCHARD_GR_ORACLE
        const uint32_t *w=words+4*count;
        assert(w[0]==result.offset && w[1]==result.mask && w[2]==result.data && w[3]==result.tail);
#endif
        if (action==Action::bind || action==Action::unbind)
            sample.instance=result.data;
        ++count;
    }

    void bind(const gr::Input &in) {
        prepare(in);
        expect(in,Action::bind,false);
        expect(in,Action::start,false);
        expect(in,Action::insert,false);
        sample.schedule=1<<20;
        expect(in,Action::wait,false);
        sample.schedule=0;
        expect(in,Action::online,false);
        ++scheduleRuns;
    }

    void retire(const gr::Input &in) {
        sample.nowUs+=channel::Runlist::budgetUs;
        sample.enginesIdle=false;
        expect(in,Action::stop,true);
        expect(in,Action::preempt,true);
        sample.preemption=1<<20;
        expect(in,Action::wait,true);
        sample.preemption=0;
        expect(in,Action::remove,true);
        sample.schedule=1<<20;
        expect(in,Action::wait,true);
        sample.schedule=0;
        sample.enginesIdle=true;
        expect(in,Action::unbind,true);
        expect(in,Action::released,true);
        assert(count==7 && list.advance(in,sample,true).action==Action::refused);
        ++sequences;
    }
};

// The owner can change state, but it never advances the production PUT.
struct Engine final : channel::EngineOwner {
    Port &sim;
    UserdFault fault;
    Binding captured{};
    Schedule *schedule=nullptr;
    unsigned drains=0;
    explicit Engine(Port &p,UserdFault f=UserdFault::none):sim(p),fault(f) {}
    uint64_t nowUs() const override { return sim.time; }
    bool acquire(const Binding &id,UserdBlock &block) override {
        if (schedule) schedule->bind(sim.in);
        assert(sim.bind(id));
        captured=id;
        block={sim.words,sizeof(sim.words),id.userd,id.generation,7};
        switch (fault) {
        case UserdFault::acquire: return false;
        case UserdFault::missing: block.words=nullptr; break;
        case UserdFault::shifted: ++block.words; break;
        case UserdFault::size: ++block.length; break;
        case UserdFault::vram: block.vram+=512; break;
        case UserdFault::generation: --block.generation; break;
        case UserdFault::noTicket: block.ticket=0; break;
        case UserdFault::dirtyGet: sim.setGet(1); break;
        case UserdFault::dirtyPut: sim.setPut(1); break;
        default: break;
        }
        return true;
    }
    bool current(const Binding &id,const UserdBlock &b) const override {
        sim.check(id);
        assert(sim.bound && b.words==sim.words && b.length==512 && b.vram==id.userd &&
               b.ticket==7 && b.generation==id.generation);
        if (fault==UserdFault::revoked && drains) return false;
        if (fault==UserdFault::lateAfter && sim.put()) sim.time=TrainingRun::stepUs;
        return !sim.put() || (fault!=UserdFault::lostAfter && fault!=UserdFault::ambiguousStop);
    }
    bool drainDeviceWrites(const Binding &id,const UserdBlock &b) override {
        assert(current(id,b) && sim.get()==sim.put() && sim.put()==(drains ? drains+1 : 0));
        ++drains;
        if (fault==UserdFault::changedGet) sim.setGet(26);
        if (fault==UserdFault::changedPut) sim.setPut(1);
        if (fault==UserdFault::late) sim.time+=TrainingRun::stepUs;
        return fault!=UserdFault::drain;
    }
    bool revoke(const Binding &id) override {
        sim.badStop=fault==UserdFault::ambiguousStop;
        if (schedule) schedule->retire(sim.in);
        return sim.stopAndInvalidate(id);
    }
    void isolate(const Binding &id) override { sim.quarantine(id); }
    bool resetConfirmed(const Binding &id) const override { return sim.independentlyReset(id); }
};

struct Device final : channel::SchedulerPort {
    const frame::Arena &arena;
    frame::Grant grant;
    const channel::Image &image;
    Port &sim;
    uint8_t snapshot[page]{};
    uint32_t words[7*4]{};
    channel::ChannelReading next{};
    unsigned writes=0,waits=0,samples=0;
    unsigned failAt=0,fault=0;
    Device(const frame::Arena &a,frame::Grant g,const channel::Image &b,Port &p)
        :arena(a),grant(g),image(b),sim(p) {}
    bool inspect(const Binding &id,channel::ScheduleReadback &r) override {
        sim.check(id);
        gr::Reservation slot{};
        assert(arena.runlist(grant,sim.in,slot) && slot.bytes==page);
        std::memcpy(snapshot,image.runlist,sizeof(image.runlist));
        const unsigned route=driven%channel::fifo::lists;
        r.before={grant.generation,grant.ticket,sim.in.routing->image.ordinal+1,slot.offset,route,3,true,true};
        r.after=r.before;
        ++r.after.ordinal;
        r.page=snapshot;
        r.bytes=sizeof(snapshot);
        next={grant.generation,grant.ticket,r.after.ordinal,0,grant.channel,grant.group,route,
              0,0,0,true,true,true,true};
#ifdef ORCHARD_GR_ORACLE
        reference_fifo(slot.offset,route,sim.in.slots.instanceVram,grant.group,grant.channel,words);
#endif
        if (fault==1) snapshot[page-1]=1;
        if (fault==2) sim.time+=channel::Runlist::budgetUs;
        return fault!=3;
    }
    bool sample(const Binding &id,channel::ChannelReading &r) override {
        sim.check(id);
        assert(sim.bound && writes<=7);
        ++samples;
        ++next.ordinal;
        next.nowUs=++sim.time;
        r=next;
        if (samples==failAt) {
            if (fault==4) return false;
            if (fault==5) ++r.nowUs;
            if (fault==6) r.ticket++;
            if (fault==7) sim.time+=channel::Runlist::budgetUs;
        }
        return true;
    }
    bool perform(const Binding &id,const channel::ChannelReading &r,channel::ChannelCommand c,
                 SubmissionWindow window) override {
        sim.check(id);
        assert(window.open(sim.time) && sim.bound && r.ordinal==next.ordinal && r.nowUs==sim.time);
        if (c.action==Action::wait) {
            assert(!c.offset && (next.schedule || next.preemption));
            ++waits;
            next.schedule=next.preemption=0;
        } else {
            const Action expected[]={Action::bind,Action::start,Action::insert,Action::stop,
                                     Action::preempt,Action::remove,Action::unbind};
            assert(writes<7 && c.action==expected[writes]);
#ifdef ORCHARD_GR_ORACLE
            const uint32_t *w=words+4*writes;
            assert(w[0]==c.offset && w[1]==c.mask && w[2]==c.data && w[3]==c.tail);
#endif
            if (c.action==Action::bind || c.action==Action::unbind) next.instance=c.data;
            if (c.action==Action::insert || c.action==Action::remove) next.schedule=1<<20;
            if (c.action==Action::preempt) next.preemption=1<<20;
            ++writes;
        }
        if (samples==failAt && fault==8) sim.time+=channel::Runlist::budgetUs;
        return !(samples==failAt && fault==9);
    }
};

#include "gp106_registers.inc"
#include "gp106_window.inc"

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

    void exercise(bool mapped,const frame::Arena &arena,frame::Grant grant,bool integrated=false) {
        QueueBacking queue;
        auto in=stage(queue);
        Port port(in);
        Engine engine(port);
        Schedule schedule{queue,arena,grant,base,layout,workspace,length};
        if (mapped && !integrated) engine.schedule=&schedule;
        Device fifo(arena,grant,base,port);
        Registers registers(fifo);
        WindowRam ram(port);
        channel::UserdWindow window(ram,arena,grant,in);
        if (integrated && !driven) checkWindows(arena,grant,in);
        channel::ScheduledEngine driver(queue,arena,grant,{in,base,layout,workspace,length},window,registers);
        channel::UserdPort device(queue,integrated ? static_cast<channel::EngineOwner &>(driver) : engine);
        auto &wire=mapped ? static_cast<channel::QueuePort &>(device) : port;
        channel::QueueControl owner(queue,wire);
        TrainingRun run(owner);
        run.advance();
        assert(run.state()==TrainingState::ready && owner.healthy(in.maps.training[vm::root]));
        assert(queue.discard()==kIOReturnBusy);
        channel::QueueControl other(queue,wire);
        TrainingRun duplicate(other);
        duplicate.advance();
        assert(duplicate.result()==TrainingRun::Result::busy && !port.stops);
        for (unsigned i=0;i<steps;++i) {
            run.advance();
            if (mapped) {
                const unsigned drains=integrated ? ram.drains : engine.drains;
                assert(drains==i+1 && port.put()==i+2 && port.get()==(i ? i+1 : 0));
                port.sent=drains;
                for (unsigned j=0;j<128;++j)
                    if (j!=channel::gpPut/4 && j!=channel::gpGet/4) assert(!port.words[j]);
            }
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
        if (integrated) {
            assert(fifo.writes==7 && fifo.waits==3 && fifo.samples==12);
            ram.compare();
            assert(ram.switches==2 && !ram.control[WindowRam::reg] && ram.checks>steps);
            ++driven;
        } else if (mapped) ++mappedRuns;
        else ++runs;
        clean();
    }

    void interruptDriver(const frame::Arena &arena,frame::Grant grant,unsigned fault,unsigned position,
                         bool useRegisters=false) {
        QueueBacking queue;
        auto in=stage(queue);
        Port port(in);
        Engine engine(port);
        Device fifo(arena,grant,base,port);
        Registers registers(fifo);
        if (useRegisters) {
            registers.fault=fault;
            registers.failAt=position;
        } else {
            fifo.fault=fault;
            fifo.failAt=position;
        }
        channel::SchedulerPort &scheduler=useRegisters ? static_cast<channel::SchedulerPort &>(registers) : fifo;
        channel::ScheduledEngine driver(queue,arena,grant,{in,base,layout,workspace,length},engine,scheduler);
        channel::UserdPort device(queue,driver);
        channel::QueueControl owner(queue,device);
        TrainingRun run(owner);
        run.advance();
        if (position>5) {
            assert(run.state()==TrainingState::ready && !port.put());
            run.cancel();
        }
        assert(run.state()==TrainingState::finished && !run.passed() && fifo.samples==position);
        const auto operations=fifo.writes+fifo.waits;
        run.advance();
        run.cancel();
        assert(fifo.samples==position && fifo.writes+fifo.waits==operations && !port.put());
        if (!position) {
            assert(run.release()==TrainingRun::Release::released && !operations && port.stops==1);
        } else {
            assert(run.release()==TrainingRun::Release::quarantined && port.holds==1 && !port.stops);
            assert(queue.discard()==kIOReturnBusy && owner.releaseAfterReset()==kIOReturnNotReady);
            assert(!bus.releases && !bus.fifo.releases);
            port.reset=true;
            assert(owner.releaseAfterReset()==kIOReturnSuccess);
        }
        assert(bus.releases==1 && bus.fifo.releases==1);
        if (useRegisters) ++registerFaults;
        else ++driveFaults;
        clean();
    }

    void rejectSchedule(const frame::Arena &arena,frame::Grant grant,unsigned fault) {
        QueueBacking queue;
        auto in=stage(queue);
        channel::Runlist prior(queue,arena,grant);
        if (fault==0) {
            assert(queue.discard()==kIOReturnSuccess);
            clean();
            in=stage(queue);
        }
        Port sim(in);
        channel::QueueControl owner(queue,sim);
        gr::Reservation slot{};
        assert(arena.runlist(grant,in,slot) && owner.claimFreshBacking());
        assert(owner.backing().checkInitialImage()==kIOReturnSuccess);
        uint8_t snapshot[page]{};
        std::memcpy(snapshot,base.runlist,sizeof(base.runlist));
        auto original=channel::RunlistReading{grant.generation,grant.ticket,in.routing->image.ordinal+1,
                                              slot.offset,3,3,true,true};
        auto a=original,b=a;
        ++b.ordinal;
        auto attempted=grant;
        auto altered=in;
        const uint8_t *data=snapshot;
        size_t n=page;
        switch (fault) {
        case 0: break; // same addresses but the old queue serial
        case 1: ++a.generation; break;
        case 2: ++b.ticket; break;
        case 3: ++attempted.ticket; break;
        case 4: ++a.ordinal; break;
        case 5: a.ordinal=~uint64_t(0); b.ordinal=0; break;
        case 6: a.ordinal=0; b.ordinal=1; break;
        case 7: ++b.offset; break;
        case 8: a.offset=b.offset=slot.offset+page; break;
        case 9: a.id=b.id=7; break;
        case 10: ++b.id; break;
        case 11: a.queues=b.queues=1; break;
        case 12: a.queues=b.queues=7; break;
        case 13: b.queues=2; break;
        case 14: a.idle=false; break;
        case 15: b.idle=false; break;
        case 16: a.exclusive=false; break;
        case 17: b.exclusive=false; break;
        case 18: ++altered.tag; break;
        case 19: ++altered.slots.group; break;
        case 20: altered.maps.fifoIOVA+=page; break;
        case 21: altered.maps.training[vm::pd0]+=page; break;
        case 22: layout.instance[0x210]^=1; break;
        case 23: data=nullptr; break;
        case 24: --n; break;
        case 25: ++n; break;
        case 26: snapshot[16]=1; break;
        case 27: snapshot[page-1]=1; break;
        case 28: bus.fifo.deviceBytes()[0]^=1; break;
        default: assert(fault<45); snapshot[fault-29]^=1;
        }
        channel::Runlist list(queue,arena,attempted);
        channel::RunlistCommand cmd{17,23};
        auto &chosen=fault==0 ? prior : list;
        assert(!chosen.encode(altered,base,layout,workspace,length,a,b,data,n,cmd));
        if (fault==22) layout.instance[0x210]^=1;
        if (fault==28) bus.fifo.deviceBytes()[0]^=1;
        std::memset(snapshot,0,sizeof(snapshot));
        std::memcpy(snapshot,base.runlist,sizeof(base.runlist));
        a=b=original;
        ++b.ordinal;
        assert(!chosen.encode(in,base,layout,workspace,length,a,b,snapshot,page,cmd));
        assert(cmd.baseWord==17 && cmd.idCount==23);
        channel::Runlist duplicate(queue,arena,grant);
        assert(duplicate.encode(in,base,layout,workspace,length,a,b,snapshot,page,cmd)==(fault==0));
        assert(!sim.bound && !sim.sent && !sim.put());
        assert(owner.releaseBacking()==kIOReturnSuccess);
        ++scheduleFaults;
        clean();
    }

    void interrupt(const frame::Arena &arena,frame::Grant grant,unsigned phase,unsigned fault) {
        QueueBacking queue;
        auto in=stage(queue);
        Port sim(in);
        channel::QueueControl owner(queue,sim);
        assert(owner.claimFreshBacking() && owner.backing().checkInitialImage()==kIOReturnSuccess);
        Schedule path{queue,arena,grant,base,layout,workspace,length};
        path.prepare(in);
        const Action actions[]={Action::bind,Action::start,Action::insert,Action::online,
            Action::stop,Action::preempt,Action::remove,Action::unbind,Action::released};
        for (unsigned i=0;i<phase;++i) path.expect(in,actions[i],i>=4);
        auto r=path.sample;
        auto altered=in;
        bool stop=phase>=4;
        switch (fault) {
        case 0: ++r.generation; break;
        case 1: ++r.ticket; break;
        case 2: --r.ordinal; break;
        case 3: ++r.channel; break;
        case 4: ++r.group; break;
        case 5: ++r.route; break;
        case 6: r.instance^=1; break;
        case 7: r.exclusive=false; break;
        case 8: r.drained=false; break;
        case 9: r.faultFree=false; break;
        case 10: r.schedule=UINT32_MAX; break;
        case 11: r.preemption=UINT32_MAX; break;
        case 12: stop=!stop; break;
        case 13: ++altered.tag; break;
        case 14: altered.maps.fifoIOVA+=page; break;
        case 15: altered.maps.training[vm::root]+=page; break;
        case 16: ++altered.slots.channel; break;
        case 17: assert(phase); r.nowUs=0; break;
        case 18:
            assert(phase && phase!=4);
            r.nowUs=11+(stop ? 4 : 0)+channel::Runlist::budgetUs;
            break;
        case 19: assert(phase<3 || phase>=7); r.enginesIdle=false; break;
        case 20:
            assert(phase==3 || phase==6 || phase==7);
            (phase==6 ? r.preemption : r.schedule)=1<<20;
            for (unsigned i=0;i<channel::Runlist::maxWaits;++i) {
                const auto w=path.list.advance(in,r,stop);
                assert(w.action==Action::wait && !w.offset && !w.data);
                ++r.ordinal;
            }
            break;
        case 21: r.schedule=r.preemption=1<<20; break;
        default: assert(false);
        }
        auto result=path.list.advance(altered,r,stop);
        assert(result.action==Action::refused && !result.offset && !result.data && !result.tail);
        assert(path.list.advance(in,path.sample,phase>=4).action==Action::refused);
        if (phase) {
            assert(owner.releaseBacking()==kIOReturnNotReady && !owner.quiesceAndUnbind());
            assert(owner.releaseAfterReset()==kIOReturnNotReady && queue.discard()==kIOReturnBusy);
            assert(sim.holds==1 && !bus.releases && !bus.fifo.releases);
            sim.reset=true;
            assert(owner.releaseAfterReset()==kIOReturnSuccess);
        } else assert(owner.releaseBacking()==kIOReturnSuccess);
        assert(!sim.sent && bus.releases==1 && bus.fifo.releases==1);
        ++sequenceFaults;
        clean();
    }

    void prematureStop(const frame::Arena &arena,frame::Grant grant) {
        QueueBacking queue;
        auto in=stage(queue);
        Port sim(in);
        Engine engine(sim);
        Schedule path{queue,arena,grant,base,layout,workspace,length};
        engine.schedule=&path;
        channel::UserdPort device(queue,engine);
        channel::QueueControl owner(queue,device);
        TrainingRun run(owner);
        run.advance();
        assert(run.state()==TrainingState::ready);
        engine.schedule=nullptr; // owner reports success without retiring the runlist
        run.cancel();
        assert(sim.stops==1 && sim.holds==1 && run.release()==TrainingRun::Release::quarantined);
        assert(path.list.advance(in,path.sample,true).action==Action::refused);
        assert(!bus.releases && !bus.fifo.releases && queue.discard()==kIOReturnBusy);
        assert(owner.releaseAfterReset()==kIOReturnNotReady);
        sim.reset=true;
        assert(owner.releaseAfterReset()==kIOReturnSuccess);
        ++sequenceFaults;
        clean();
    }

    void rejectMapped(UserdFault f) {
        QueueBacking queue;
        auto in=stage(queue);
        Port port(in);
        Engine engine(port,f);
        channel::UserdPort device(queue,engine);
        channel::QueueControl owner(queue,device);
        TrainingRun run(owner);
        run.advance();
        run.advance();
        assert(!run.passed() && run.state()==TrainingState::finished && !run.verifiedSteps());
        const bool changed=f==UserdFault::dirtyPut || f==UserdFault::changedPut;
        const uint32_t expected=f>=UserdFault::lateAfter ? 2 : changed ? 1 : 0;
        assert(port.put()==expected && port.stops==1 && engine.drains<=1);
        run.advance();
        assert(port.put()==expected && port.stops==1 && engine.drains<=1);
        if (f==UserdFault::ambiguousStop) {
            assert(port.holds==1 && !bus.releases && !bus.fifo.releases);
            assert(owner.releaseAfterReset()==kIOReturnNotReady && queue.discard()==kIOReturnBusy);
            port.reset=true;
            port.bound=false;
            assert(owner.releaseAfterReset()==kIOReturnSuccess);
        }
        assert(bus.releases==1 && bus.fifo.releases==1);
        ++mappedFaults;
        clean();
    }

    void wrongLease(unsigned fault) {
        QueueBacking queue;
        auto in=stage(queue);
        Port sim(in);
        Engine engine(sim);
        channel::UserdPort device(queue,engine);
        channel::QueuePort &wire=device;
        channel::QueueControl owner(queue,wire);
        TrainingRun run(owner);
        run.advance();
        assert(run.state()==TrainingState::ready);
        Binding id=engine.captured;
        unsigned offset=channel::gpPut,before=0,after=2;
        SubmissionWindow window{0,TrainingRun::stepUs};
        switch (fault) {
        case 0: ++id.generation; break;
        case 1: id.root+=page; break;
        case 2: id.fifo+=page; break;
        case 3: id.instance+=page; break;
        case 4: id.userd+=512; break;
        case 5: ++id.channel; break;
        case 6: ++id.group; break;
        case 7: id.runQueue^=1; break;
        case 8: ++id.tag; break;
        case 9: offset=channel::gpGet; break;
        case 10: ++offset; break;
        case 11: offset=~0u; break;
        case 12: ++before; break;
        case 13: --after; break;
        case 14: ++after; break;
        case 15: ++window.started; break;
        case 16: ++window.duration; break;
        case 17: window.duration=0; break;
        case 18: bus.fifo.deviceBytes()[7]^=1; break;
        default: assert(false);
        }
        assert(!wire.publish(id,offset,before,after,window));
        // A corrected request must not recover a faulted publication.
        assert(!wire.publish(engine.captured,channel::gpPut,0,2,{0,TrainingRun::stepUs}));
        assert(!engine.drains && !sim.get() && !sim.put());
        run.cancel();
        assert(sim.stops==1 && bus.releases==1 && bus.fifo.releases==1);
        ++mappedFaults;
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

void stagedQueue(gr::Input input,gr::Input placed,channel::Image &base,gr::Overlay &layout,
                 uint8_t *workspace,size_t length,bool stress,const frame::Arena &arena,frame::Grant grant) {
    Scene scene{input,base,layout,workspace,length};
    Scene mapped{placed,base,layout,workspace,length};
    if (stress) {
        scene.testFailures();
        for (unsigned i=0;i<45;++i) mapped.rejectSchedule(arena,grant,i);
        for (unsigned i=0;i<9;++i) {
            for (unsigned j=0;j<17;++j) mapped.interrupt(arena,grant,i,j);
            if (i) mapped.interrupt(arena,grant,i,17);
            if (i && i!=4) mapped.interrupt(arena,grant,i,18);
            if (i<3 || i>=7) mapped.interrupt(arena,grant,i,19);
            if (i==3 || i==6 || i==7) mapped.interrupt(arena,grant,i,20);
            mapped.interrupt(arena,grant,i,21);
        }
        mapped.prematureStop(arena,grant);
        for (unsigned f=1;f<=3;++f) mapped.interruptDriver(arena,grant,f,0);
        for (unsigned f=4;f<=9;++f) for (unsigned n=1;n<=12;++n) {
            if (f>=8 && (n==5 || n==12)) continue; // No perform on either terminal reading.
            mapped.interruptDriver(arena,grant,f,n);
        }
        for (unsigned f=1;f<=10;++f) mapped.interruptDriver(arena,grant,f,0,true);
        for (unsigned f=28;f<=36;++f) mapped.interruptDriver(arena,grant,f,0,true);
        for (unsigned f=11;f<=27;++f) for (unsigned n=1;n<=12;++n) {
            if (f<=12 && n!=3 && n!=9) continue; // Between page and commit.
            if (f==14 && n!=4 && n!=8 && n!=10) continue; // Waits only.
            if (f==18 && n!=2 && n!=6) continue; // Masked control updates.
            if (f>=19 && (n==5 || n==12)) continue;
            mapped.interruptDriver(arena,grant,f,n,true);
        }
        for (unsigned i=1;i<=static_cast<unsigned>(UserdFault::ambiguousStop);++i)
            mapped.rejectMapped(static_cast<UserdFault>(i));
        for (unsigned i=0;i<19;++i) mapped.wrongLease(i);
    }
    for (unsigned mode=0;mode<8;++mode) {
        bus.buffered=mode&1;
        bus.fifo.buffered=mode&2;
        bus.fifo.first=(1ULL<<vm::dmaBits)-page;
        if (mode&4) {
            mapped.exercise(true,arena,grant);
            bus.buffered=mode&1;
            bus.fifo.buffered=mode&2;
            bus.fifo.first=(1ULL<<vm::dmaBits)-page;
            mapped.exercise(true,arena,grant,true);
        } else scene.exercise(false,arena,grant);
    }
    if (runs==32)
        std::printf("GP106 queue: %u simulated runs x %u steps, %u faults rejected. No GPU execution.\n",
                    runs,steps,faults);
    if (mappedRuns==32)
        std::printf("GP106 USERD: %u hosted blocks x %u steps, %u faults rejected. No hardware mapping.\n",
                    mappedRuns,steps,mappedFaults);
    if (mappedRuns==32) {
        assert(scheduleRuns==33 && scheduleFaults);
        std::printf("GP106 runlist: %u simulated bindings, %u rejections. No hardware submission.\n",
                    scheduleRuns,scheduleFaults);
        assert(sequences==32 && sequenceFaults==186);
        assert(driven==32 && driveFaults==71);
        assert(registerFaults==166);
        assert(windowFaults==39);
        std::printf("GP106 USERD window: %u runs through a RAM aperture, %u lease and transition faults.\n",
                    driven,windowFaults);
        std::printf("GP106 register port: %u full runs, %u faulted transitions. RAM only.\n",
                    driven,registerFaults);
        std::printf("GP106 integrated scheduler: %u simulated training runs, %u failed handoffs. No GPU writes.\n",
                    driven,driveFaults);
        std::printf("GP106 FIFO: %u complete sequences, %u refused or held. Host records only.\n",
                    sequences,sequenceFaults);
    }
}
