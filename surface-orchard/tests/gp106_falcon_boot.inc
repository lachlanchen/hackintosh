// SPDX-License-Identifier: MIT
// Host only. The virtual controller accounts for every operation, including
// the write that reaches the device but reports failure to the caller.
#include "../gpu/gp106/FalconBoot.hpp"

extern "C" unsigned oracleBoot(uint32_t *,unsigned,uint64_t,uint32_t,uint32_t,
                              const uint8_t *,const uint8_t *,uint32_t,bool,bool,bool);

namespace falconio {
using namespace map;
using Engine=BootstrapEngine;
using State=Engine::State;
constexpr uint64_t high=uint64_t(1)<<32;
#ifdef ORCHARD_QUEUE_WINDOW
constexpr Backing backing{1,2,3,{high,high+8192,high+16384,high+24576,high+32768},high+40960};
#else
constexpr Backing backing{1,2,3,{high,high+4096,high+8192,high+12288,high+16384},high+20480};
#endif
constexpr sec2boot::Window window{0,4096};
constexpr sec2boot::Queues queues{{512,768,0},{768,1024,0}};
constexpr uint32_t capacity=96|(128<<9);
constexpr Attempt load{1,2,3,7,5000,capacity},unload{1,2,3,8,15000,capacity};

enum class Fault {
    none, disappeared, stale, deadline, backward, debug, scrub, pending, running,
    size, noIrq, noBind, noSwitch, sentinel, noHalt, noHaltIRQ, mailbox, unstable,
    noClear, outside, firstPage, lastPage, moved, denied, queue, changed, badScrub, badIdle
};

class Device final : public BootPort, public sec2boot::QueuePort {
public:
    static constexpr unsigned max=192;
    uint32_t trace[2*max]{},regs[1024]{},seed=0;
    uint64_t time=0,instance=0;
    Attempt epoch{};
    BankPlacement bank{};
    Unit unit=Unit::sec2;
    unsigned count=0,calls=0,cut=0,regions=0,queuesStarted=0;
    Engine *cancelTarget=nullptr;
    bool nested=false;
    bool alias=false,events=false,started=false,failed=false;
    Fault fault=Fault::none;

    bool event() {
        assert(!failed);
        failed=++calls==cut;
        if (failed && cancelTarget) {
            if (nested) assert(!cancelTarget->step(backing));
            else cancelTarget->cancel();
            return true; // A stale success cannot restart a closed controller.
        }
        return !failed;
    }
    bool claim(Unit u,const Attempt &a,const Layout &layout,const Bootstrap &) override {
        assert(!events && !queuesStarted && a.reset>epoch.reset && a.issuedUs>=time);
        epoch=a;
        unit=u;
        instance=layout.instance.offset;
        bank=layout.banks;
        std::memset(regs,0,sizeof(regs));
        for (unsigned reg : {0x48,0x58,0x90,0xa4,0x604}) regs[reg/4]=seed;
        regs[0x108/4]=a.hwcfg;
        regs[0x08/4]=0x200;
        count=0;
        time=a.issuedUs;
        started=false;
        return event();
    }
    bool access(Access a) {
        assert(a.unit==unit && a.reset==epoch.reset && a.domain==epoch.domain);
        const auto p=a.permit;
        assert(p.generation==epoch.generation && p.ticket==epoch.ticket);
        assert(time==p.earliestUs && time<p.beforeUs);
        return event();
    }
    bool owned(Access a,sec2boot::Stamp &t) override {
        if (!access(a)) return false;
        t={epoch.generation,++time};
        if (fault==Fault::stale) ++t.generation;
        if (fault==Fault::deadline) t.us=a.permit.beforeUs;
        if (fault==Fault::backward) t.us-=2;
        return true;
    }
    bool read(Access a,Status reg,uint32_t &v) override {
        if (!access(a)) return false;
        if (reg==Status::pmuDebug) assert(unit==Unit::pmu);
        if (reg==Status::sec2Debug) assert(unit==Unit::sec2);
        assert(unsigned(reg)<sizeof(regs));
        v=regs[unsigned(reg)/4];
        if (fault==Fault::disappeared) v=UINT32_MAX;
        if (fault==Fault::badScrub && reg==Status::scrub) v=0xdead0000;
        if (fault==Fault::badIdle && reg==Status::control) v=0xbad00000;
        if (fault==Fault::size && reg==Status::size) ++v;
        if (fault==Fault::debug && (reg==Status::sec2Debug || reg==Status::pmuDebug)) v|=1<<20;
        if (fault==Fault::scrub && reg==Status::scrub) v|=2;
        if (fault==Fault::pending && reg==Status::irq) v|=8;
        if (fault==Fault::running && reg==Status::control) v|=2;
        if (fault==Fault::sentinel && reg==Status::mailbox && !started) ++v;
        if (fault==Fault::mailbox && reg==Status::mailbox && started) v^=29;
        if (fault==Fault::unstable && reg==Status::mailbox && started) ++regs[0x40/4];
        if (fault==Fault::changed && events && reg==Status::control) v&=~16u;
        return true;
    }
    bool write(Access a,Command reg,uint32_t v) override {
        assert(count<max && unsigned(reg)<sizeof(regs));
        trace[2*count]=unsigned(reg);
        trace[2*count+1]=v;
        ++count;
        regs[unsigned(reg)/4]=v;
        switch (reg) {
        case Command::request:
        case Command::pmuInstance:
            assert((reg==Command::request)==(unit==Unit::sec2));
            if (fault!=Fault::noBind) regs[0xdc/4]=0x5500;
            if (unit==Unit::sec2 && fault!=Fault::noIrq) regs[2]|=8;
            break;
        case Command::clear:
            if (fault!=Fault::noClear || v!=16) regs[2]&=~v;
            break;
        case Command::ack:
            if (fault!=Fault::noSwitch) regs[0xdc/4]=0x500;
            break;
        case Command::control:
        case Command::alias:
            if (events) {
                assert(started && regions==2 && (reg==Command::alias)==alias);
            } else {
                assert(!started && reg==Command::control && v==2);
                started=true;
                if (fault!=Fault::noHalt) regs[0x100/4]=alias ? 0x50 : 0x10;
                if (fault!=Fault::noHaltIRQ) regs[2]|=16;
                regs[0x40/4]=unit==Unit::pmu ? 29 : 0;
            }
            break;
        default: break;
        }
        return access(a);
    }
    bool protectedRegion(Access a,uint32_t &first,uint32_t &end) override {
        assert(started && unit==Unit::sec2 && !(regs[2]&16) && regions<2);
        first=(bank.shadowStart+Plan::bankBytes)>>8;
        end=(bank.shadowStart+bank.allocationBytes-0x20000)>>8;
        if (fault==Fault::outside) first-=256;
        if (fault==Fault::firstPage) first|=16;
        if (fault==Fault::lastPage) end|=16;
        if (fault==Fault::moved && regions) end^=1;
        ++regions;
        return access(a);
    }
    bool allowServiceEvents(Access a) override {
        assert(!events && regs[0x14/4]==UINT32_MAX && regions==2);
        events=true;
        return access(a) && fault!=Fault::denied;
    }
    bool owned(const sec2boot::Lease &l,sec2boot::Stamp &t) override {
        assert(events && !queuesStarted && l.ticket==epoch.ticket);
        assert(l.authenticatedAt.generation==epoch.generation && l.authenticatedAt.us==time);
        assert(sec2boot::reportMatches(l.load,false) && sec2boot::regionMatches(bank,l.start,l.limit));
        ++queuesStarted;
        t=l.authenticatedAt;
        return event() && fault!=Fault::queue;
    }
    bool read(sec2boot::Permit,sec2boot::Input,uint32_t &) override { std::abort(); }
    bool write(sec2boot::Permit,sec2boot::Output,uint32_t) override { std::abort(); }
};

static void compareTrace(const Components &c,bool service,const Device &d,
                         const Layout &layout,Bootstrap &expected) {
    const bool pmu=d.unit==Unit::pmu;
    uint32_t reference[Device::max*2]{};
    auto *code=pmu ? expected.pmuBoot : expected.sec2Boot;
    auto *record=pmu ? expected.pmuDmem : expected.sec2Dmem;
    auto *vector=pmu ? &expected.pmuStart : &expected.sec2Start;
    orchard_hs_reference(pmu ? c.unloadBoot.p : c.loadBoot.p,pmu ? c.unload.p : c.load.p,
        pmu,pmu ? layout.images.unloadVA : layout.images.loadVA,layout.banks.shadowStart,
        pmu ? expected.unloadPages : expected.loadPages,code,record,vector);
    const auto words=oracleBoot(reference,Device::max,layout.instance.offset,d.epoch.hwcfg,
                                d.seed,code,record,*vector,pmu,service,d.alias);
    assert(words==d.count && !std::memcmp(reference,d.trace,8*words));
}

struct Rig {
    Device d;
    Space space{d};
    Layout layout{};
    Bootstrap image{},expected{};
    Engine engine{space,d,image};

    Rig(const Components &c,uint64_t base=high,bool confirmed=true) {
        constexpr frame::Sample a{1,1,0x136000a1,0x307},b{1,2,0x136000a1,0x307};
        const frame::Grant g{1,5,{base,64*1024*1024},64,1,1,0};
        Mirror staging{},first{},second{};
        assert(space.prepare(a,b,g,backing,layout,staging));
        assert(stageBootstrap(c,layout.banks,layout.images,image));
        if (confirmed) {
            first=second=staging;
            assert(space.confirm(backing,first,backing,second));
        }
    }

    void compare(const Components &c,bool service) { compareTrace(c,service,d,layout,expected); }

    bool through(State last) {
        for (unsigned i=0;i<10 && engine.state()!=last;++i) if (!engine.step(backing)) return false;
        assert(engine.state()==last);
        return true;
    }

    bool run(bool service,Attempt start=load,Attempt stop=unload) {
        if (!engine.load(backing,start) || !through(State::loaded)) return false;
        if (service) return engine.service(backing,window,queues);
        return engine.unload(backing,stop) && through(State::unloaded);
    }

    void stopped() {
        const unsigned at=d.calls;
        const auto before=engine.state();
        assert(before==(d.count || d.unit==Unit::pmu ? State::isolated : State::refused));
        assert(!engine.load(backing,load) && !engine.step(backing));
        assert(!engine.service(backing,window,queues) && !engine.unload(backing,unload));
        engine.cancel();
        assert(engine.state()==before && at==d.calls);
    }
};

unsigned compare(const Components &c) {
    unsigned total=0;
    for (uint64_t base : {uint64_t(Plan::bankBytes),high-Plan::bankBytes,high,high+pageBytes})
    for (uint32_t seed : {0u,0x7f64bfc1u,0x81000006u})
    for (uint32_t size : {41u|(16u<<9),capacity,511u|(511u<<9)})
    for (unsigned mode=0;mode<3;++mode) {
        const bool service=mode!=0;
        Rig r(c,base);
        r.d.alias=mode==2;
        r.d.seed=seed;
        auto a=load;
        a.hwcfg=size;
        auto b=unload;
        b.hwcfg=size==capacity ? 10|(1<<9) : size;
        assert(r.engine.load(backing,a) && r.through(State::loaded));
        if (service) {
            assert(r.engine.service(backing,window,queues) && r.d.queuesStarted==1);
            assert(r.engine.state()==State::service);
        }
        r.compare(c,service);
        total+=r.d.count;
        if (!service) {
            assert(r.engine.unload(backing,b) && r.through(State::unloaded));
            assert(!r.d.queuesStarted && !r.d.events);
            r.compare(c,false);
            total+=r.d.count;
            const auto at=r.d.calls;
            r.engine.cancel();
            assert(!r.engine.step(backing) && !r.engine.unload(backing,b));
            assert(r.d.calls==at && r.engine.state()==State::unloaded);
        }
    }
    return total;
}

unsigned interruptions(const Components &c) {
    unsigned total=0;
    for (bool service : {false,true}) {
        Rig success(c);
        assert(success.run(service));
        for (unsigned stop=1;stop<=success.d.calls;++stop) for (unsigned kind=0;kind<3;++kind) {
            Rig r(c);
            r.d.cut=stop;
            if (kind) r.d.cancelTarget=&r.engine;
            r.d.nested=kind==2;
            assert(!r.run(service) && r.d.failed && r.d.calls==stop);
            r.stopped();
            ++total;
        }
    }
    return total;
}

void reject(const Components &c) {
    for (Fault fault : {Fault::disappeared,Fault::stale,Fault::deadline,Fault::backward,
        Fault::debug,Fault::scrub,Fault::pending,Fault::running,Fault::size,Fault::sentinel,
        Fault::noHaltIRQ,Fault::mailbox,Fault::unstable,Fault::noClear,Fault::outside,
        Fault::firstPage,Fault::lastPage,Fault::moved,Fault::denied,Fault::queue,Fault::changed,
        Fault::badScrub,Fault::badIdle}) {
        Rig r(c);
        r.d.fault=fault;
        assert(!r.run(true));
        if (fault==Fault::badScrub || fault==Fault::badIdle) assert(!r.d.count);
        if (fault==Fault::firstPage || fault==Fault::lastPage)
            assert(r.d.regions==1 && !r.d.events && !r.d.queuesStarted);
        r.stopped();
    }
    for (Fault fault : {Fault::noIrq,Fault::noBind,Fault::noSwitch,Fault::noHalt}) {
        Rig r(c);
        r.d.fault=fault;
        assert(r.engine.load(backing,load));
        const auto at=fault==Fault::noSwitch ? State::switchContext :
                      fault==Fault::noHalt ? State::awaitHalt : State::bind;
        assert(r.through(at));
        assert(r.engine.step(backing) && r.engine.state()==at);
        r.d.fault=Fault::deadline;
        assert(!r.engine.step(backing));
        r.stopped();
    }
    for (auto stage : {State::bind,State::switchContext,State::codeFirst,State::codeSecond,
                       State::descriptor,State::launch,State::awaitHalt,State::region,State::loaded}) {
        Rig r(c);
        assert(r.engine.load(backing,load) && r.through(stage));
        auto different=backing;
        different.load[4]^=pageBytes;
        const unsigned before=r.d.calls;
        assert(!r.engine.step(different) && r.d.calls==before);
        r.stopped();
    }
    for (unsigned i=0;i<10;++i) {
        Rig r(c);
        auto a=load;
        if (i==0) ++a.domain;
        if (i==1) ++a.ticket;
        if (i==2) ++a.generation;
        if (i==3) a.reset=0;
        if (i==4) a.issuedUs=0;
        if (i==5) a.issuedUs=UINT64_MAX-2000000;
        if (i==6) a.hwcfg=40|(16<<9);
        if (i==7) a.hwcfg=41|(15<<9);
        if (i==8) ++r.image.sec2Start;
        if (i==9) ++r.image.pmuStart;
        assert(!r.engine.load(backing,a) && !r.d.count);
        r.stopped();
    }
    for (unsigned i=0;i<76*2+72;++i) {
        Rig r(c);
        auto &x=r.image;
        uint8_t *field=i<76 ? x.sec2Dmem+i : i<152 ? x.pmuDmem+(i-76) :
                       x.loadPages+10496+528+(i-152);
        *field^=1;
        assert(!r.engine.load(backing,load) && !r.d.calls);
        r.stopped();
    }
    for (unsigned i=0;i<6;++i) {
        Rig r(c);
        assert(r.engine.load(backing,load) && r.through(State::loaded));
        if (i==0) assert(!r.engine.unload(backing,load));
        if (i==1) assert(!r.engine.service(backing,window,{}));
        if (i==2) {
            r.d.fault=Fault::mailbox;
            assert(r.engine.unload(backing,unload) && !r.through(State::unloaded));
        }
        if (i==3) {
            assert(r.engine.service(backing,window,queues));
            assert(!r.engine.unload(backing,unload));
        }
        if (i==4) {
            auto a=unload;
            a.hwcfg=9|(1<<9);
            assert(!r.engine.unload(backing,a));
        }
        if (i==5) {
            auto a=unload;
            a.issuedUs=load.issuedUs;
            assert(!r.engine.unload(backing,a));
        }
        r.stopped();
    }
    Rig noMirror(c,high,false);
    assert(!noMirror.engine.load(backing,load) && !noMirror.d.calls);
    noMirror.stopped();
}
}

static void verifyController(const Components &c) {
    const auto matches=falconio::compare(c),stops=falconio::interruptions(c);
    falconio::reject(c);
    std::printf("Falcon startup: %u ordered writes matched; %u interrupted accesses. Host only.\n",
                matches,stops);
}
