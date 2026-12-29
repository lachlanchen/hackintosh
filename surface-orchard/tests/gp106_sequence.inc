// SPDX-License-Identifier: MIT
using PI=pp::Input;
using PO=pp::Output;
using PR=pp::Route;
using PC=pp::Clock;
using PP=pp::Progress;
using Words=std::vector<uint32_t>;
constexpr pp::Request selected{first.generation,first.us,first.hwcfg,true};
enum class Break { none, fail, vanish, rewind, expire, noDelay, stuckBusy, dirty, reset,
                   misread, noHalt, noMarker, noCause, clearLost, clearStuck, shrink, extra,
                   foreignMask, staleService, clockMoved, badMask, badDest, droppedRoute, lateDest };

struct Chip final : pp::Transport {
    Break fault=Break::none;
    uint64_t time=first.us;
    unsigned failAt=0,calls=0,changes=0,starts=0,clears=0,polls=0,busy=0;
    uint32_t engine=0,control=0,scratch=0,interrupts=0;
    uint32_t mask=0,dest=0,onHalt=0,afterClear=0;
    uint32_t external=0,whenRunning=0,whenCleared=0;
    PI inject=PI::idle;
    uint32_t substitute=0;
    bool afterWrite=false;
    unsigned replaced=0;
    pp::Controls grants{first.generation,0x12500001,0x0c500043,PC::production,PC::production};
    bool lost=false,save=false;
#ifdef ORCHARD_PMU_POLL
    bool polled=false;
#endif
    Words ops;
#ifdef ORCHARD_GP106_NESTED
    Words writePoints;
    bool releaseOnReset=false;
    PI resetFault=PI::idle;
    uint32_t resetValue=0;
#endif
    bool edge() {
        assert(!lost);
        if (++calls!=failAt) return true;
        if (fault==Break::fail) { lost=true; return false; }
        if (fault==Break::vanish) lost=true;
        if (fault==Break::rewind) time=first.us-1;
        if (fault==Break::expire) time=first.us+5000000;
        return true;
    }
    uint64_t now(uint64_t generation) override {
        assert(generation==first.generation);
        return lost ? 0 : time;
    }
#ifdef ORCHARD_NESTED_LOAD
    bool load(PO reg,uint32_t value,uint32_t hwcfg,uint32_t marker) override {
        assert((reg==PO::instruction || reg==PO::data) && !starts && !clears);
        uint32_t sample=0;
        return write(reg,value) && read(PI::size,sample) && sample==hwcfg &&
               read(PI::control,sample) && !sample && read(PI::scratch,sample) && sample==marker;
    }
#endif
    bool read(PI reg,uint32_t &out) override {
        if (!edge()) return false;
        switch (reg) {
        case PI::engine: out=fault==Break::reset ? 1 : fault==Break::misread ? 0 : engine; break;
        case PI::idle: out=fault==Break::stuckBusy ? 2 : 0; break;
        case PI::dma: out=fault==Break::dirty && changes ? 4 : 0; break;
        case PI::size: out=first.hwcfg+(fault==Break::shrink && changes ? 1 : 0); break;
        case PI::irq: out=interrupts; break;
        case PI::externalStatus: out=external; break;
        case PI::control: out=control; break;
        case PI::scratch: out=scratch; break;
        case PI::mask: out=mask; break;
        case PI::destination: out=dest; break;
        }
#ifdef ORCHARD_GP106_NESTED
        if (resetValue && releaseOnReset && !control && !starts && reg==resetFault) out=resetValue;
#endif
        if (substitute && !replaced && reg==inject && (!afterWrite || changes)) {
            replaced=calls;
            out=substitute;
        }
        return true;
    }
    void append(uint32_t port,uint32_t value) {
        ++changes;
        if (save) { ops.push_back(port); ops.push_back(value); }
#ifdef ORCHARD_GP106_NESTED
        if (save) writePoints.push_back(calls+1);
#endif
    }
    bool controls(pp::Controls &out) override {
        if (!edge()) return false;
        out=grants;
        if (changes) {
            if (fault==Break::foreignMask) out.nonstall^=2;
            if (fault==Break::staleService) ++out.generation;
            if (fault==Break::clockMoved) out.subsystem=PC::leave;
        }
        return true;
    }
    bool route(PR alias,uint32_t before,uint32_t after) override {
        auto &word=alias==PR::disableNonstall ? grants.nonstall : grants.stall;
        assert(word==before);
        assert(after==(alias==PR::enableStall ? before|pp::pmuUnit : before&~pp::pmuUnit));
        append(uint32_t(alias),pp::pmuUnit);
        if (!edge()) return false;
        if (fault!=Break::droppedRoute) word=after;
        return true;
    }
    bool write(PO reg,uint32_t value) override {
        append(uint32_t(reg),value);
        if (!edge()) return false;
        if (reg==PO::engine) {
#ifdef ORCHARD_GP106_NESTED
            if (releaseOnReset && engine==pp::resetOn && value==pp::resetOff) control=0;
#endif
            engine=value;
        }
        if (reg==PO::clearMask) mask&=~value;
        if (reg==PO::setMask && fault!=Break::badMask) mask|=value;
        if (reg==PO::destination && fault!=Break::badDest) dest=value;
        if (reg==PO::start) {
            assert(value==2 && starts==clears);
#ifdef ORCHARD_PMU_POLL
            if (polled) assert(grants.stall==pp::pmuUnit && !grants.nonstall);
            else
#endif
                assert(grants.stall==0x13500001 && grants.nonstall==0x0c500043);
            assert(mask==0xf3 && dest==0xff01ff52);
            external|=whenRunning;
            ++starts;
        }
        if (reg==PO::clear) {
            assert(value==16 && (interrupts&value) && starts==clears+1);
            ++clears;
            if (fault!=Break::clearStuck) interrupts&=~value;
            interrupts|=afterClear;
            external|=whenCleared;
            if (fault!=Break::clearLost) control=0;
            if (fault==Break::lateDest && clears==2) dest^=1;
        }
        return true;
    }
    bool delay(unsigned us) override {
        if (!edge()) return false;
        if (fault!=Break::noDelay) time+=us;
        if (starts>clears && ++polls>busy) {
            assert(us==100);
            if (fault!=Break::noHalt) control=16;
            if (fault!=Break::noMarker) scratch=2;
            if (fault!=Break::noCause) interrupts=16|onHalt|(fault==Break::extra ? 4 : 0);
        }
        return true;
    }
    pp::Receipt exercise(orchard::firmware::Bytes image,pp::Request request=selected) {
        pp::Sequence sequence;
        const auto result=sequence.run(*this,image,request);
        const auto edges=calls;
        assert(sequence.run(*this,image,request).state==PP::refused && edges==calls);
        return result;
    }
};

unsigned comparedPorts=0;
#ifdef ORCHARD_PMU_REFERENCE
extern "C" unsigned nvgpu_sequence(const uint32_t *,unsigned,uint32_t *,unsigned,unsigned);
#endif
void policyCase(orchard::firmware::Bytes image,bool both,unsigned busy,const Words &steps,unsigned policy) {
    Chip chip;
    if (!(policy&1)) chip.grants.subsystem=PC::leave;
    if (!(policy&2)) chip.grants.block=PC::leave;
    chip.busy=busy;
    chip.save=true;
    auto job=selected;
    job.preos=both;
    const auto result=chip.exercise(image,job);
    assert(result.state==PP::completed && result.transfer==di::Result::traceComplete &&
           chip.starts==chip.clears && chip.starts==(both ? 2u : 1u) && chip.polls==busy+chip.starts);
    comparedPorts+=chip.changes;
#ifdef ORCHARD_PMU_REFERENCE
    // One entry per transfer plus room for reset, interrupt and clock writes.
    Words nv(steps.size()+128);
    const auto n=nvgpu_sequence(steps.data(),steps.size(),nv.data(),nv.size(),policy);
    assert(n==chip.ops.size() && !std::memcmp(chip.ops.data(),nv.data(),n*4));
#else
    assert(chip.ops.size()>steps.size()-2*chip.polls);
#endif
}
void sequenceCase(orchard::firmware::Bytes image,bool both,unsigned busy,const Words &steps) {
    for (unsigned policy=0;policy<4;++policy) policyCase(image,both,busy,steps,policy);
}

void invalidReadWords(orchard::firmware::Bytes image) {
    unsigned refused=0,isolated=0,missed=0;
    for (auto word : {0xbad00000u,0xbadf5040u,0xdead0000u,0xdead0010u,UINT32_MAX}) {
        for (bool late : {false,true}) {
            for (PI input : {PI::idle,PI::engine,PI::dma,PI::size,PI::control,PI::irq,
                             PI::externalStatus,PI::mask,PI::destination,PI::scratch}) {
                // The destination is never read until it has been programmed.
                if (!late && input==PI::destination) continue;
                Chip chip;
                chip.inject=input;
                chip.afterWrite=late;
                chip.substitute=word;
                auto result=chip.exercise(image);
                assert(chip.replaced);
                if (result.state!=(late ? PP::isolated : PP::refused) ||
                    bool(chip.changes)!=late || chip.calls!=chip.replaced) ++missed;
                else if (late) ++isolated;
                else ++refused;
            }
        }
        for (bool stall : {false,true}) {
            Chip chip;
            (stall ? chip.grants.stall : chip.grants.nonstall)=word;
            if (chip.exercise(image).state!=PP::refused || chip.changes) ++missed;
            else ++refused;
        }
    }
    std::printf("PPWR invalid words: %u refused, %u isolated, %u missed. No hardware.\n",
                refused,isolated,missed);
    if (missed) std::exit(1);
}

void sequenceInterruptions() {
    auto input=romFixture(0,0,false,true,1);
    orchard::firmware::Bytes image{input.data(),input.size()};
    Chip base;
    assert(base.exercise(image).state==PP::completed && base.starts==2);
    invalidReadWords(image);
    unsigned faults=0;
    for (auto fault : {Break::fail,Break::vanish,Break::rewind,Break::expire}) {
        for (unsigned i=1;i<=base.calls;++i) {
            Chip chip;
            chip.failAt=i;
            chip.fault=fault;
            const auto result=chip.exercise(image);
            assert(chip.calls==i && result.state==(chip.changes ? PP::isolated : PP::refused));
            assert(result.transfer!=di::Result::traceComplete);
            ++faults;
        }
    }
    for (auto fault : {Break::noDelay,Break::stuckBusy,Break::dirty,Break::reset,Break::misread,
                       Break::noMarker,Break::noHalt,Break::noCause,Break::clearLost,Break::clearStuck,
                       Break::shrink,Break::foreignMask,Break::staleService,Break::clockMoved,
                       Break::badMask,Break::badDest,Break::droppedRoute}) {
        Chip chip;
        chip.fault=fault;
        const auto result=chip.exercise(image);
        const bool early=fault==Break::reset || fault==Break::stuckBusy;
        assert(result.state==(early ? PP::refused : PP::isolated));
        assert((chip.changes==0)==early && chip.starts<2 && chip.clears<=1);
        if (fault==Break::noHalt || fault==Break::noMarker) {
            assert(result.transfer==di::Result::timedOut && chip.polls==20000 && !chip.clears);
        }
        ++faults;
    }
    Chip extra;
    extra.fault=Break::extra;
    assert(extra.exercise(image).state==PP::completed && extra.interrupts==4);
    for (const auto cause:{2u,32u,64u}) {
        Chip pending,during,following;
        pending.interrupts=cause;
        during.onHalt=cause;
        following.afterClear=cause;
        assert(pending.exercise(image).state==PP::refused && !pending.changes);
        assert(during.exercise(image).state==PP::isolated && during.starts==1 && !during.clears);
        assert(following.exercise(image).state==PP::isolated && following.starts==1 && following.clears==1);
        assert(during.interrupts==(16|cause) && following.interrupts==cause);
        faults+=3;
    }
    for (const auto error:{1u<<31,0xffffffffu}) {
        Chip pending,during,following;
        pending.external=error;
        during.whenRunning=error;
        following.whenCleared=error;
        assert(pending.exercise(image).state==PP::refused && !pending.changes);
        assert(during.exercise(image).state==PP::isolated && during.starts==1 &&
               !during.clears && !during.polls);
        assert(following.exercise(image).state==PP::isolated && following.starts==1 && following.clears==1);
        assert(during.external==error && following.external==error);
        faults+=3;
    }
    Chip late;
    late.fault=Break::lateDest;
    assert(late.exercise(image).state==PP::isolated && late.clears==2);
    ++faults;
    for (unsigned i=0;i<13;++i) {
        Chip chip;
        auto request=selected;
        if (!i) request.issuedUs=0;
        if (i==1) request.issuedUs++;
        if (i==2) request.generation=0;
        if (i==3) request.hwcfg++;
        if (i==4) chip.control=16;
        if (i==5) chip.scratch=2;
        if (i==6) chip.mask=1;
        if (i==7) chip.grants.block=PC::unknown;
        if (i==8) chip.grants.stall|=pp::pmuUnit;
        if (i==9) chip.grants.nonstall|=pp::pmuUnit;
        if (i==10) chip.grants.generation++;
        if (i==11) chip.grants.subsystem=PC(7);
        if (i==12) image.size=10;
        assert(chip.exercise(image,request).state==PP::refused && !chip.changes);
        ++faults;
    }
    std::printf("PPWR: %u port operations, %u interruptions, no hardware.\n",comparedPorts,faults);
}
