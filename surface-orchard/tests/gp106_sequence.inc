// SPDX-License-Identifier: MIT
using PI=pp::Input;
using PO=pp::Output;
using PS=pp::Service;
using PP=pp::Progress;
using Words=std::vector<uint32_t>;
constexpr pp::Request selected{first.generation,first.us,first.hwcfg,true};
enum class Break { none, fail, vanish, rewind, expire, noDelay, stuckBusy, dirty, reset,
                   misread, noHalt, noMarker, noCause, clearLost, clearStuck, shrink, extra };

struct Chip final : pp::Transport {
    Break fault=Break::none;
    uint64_t time=first.us;
    unsigned failAt=0,calls=0,changes=0,starts=0,clears=0,polls=0,busy=0;
    uint32_t engine=0,control=0,scratch=0,interrupts=0;
    bool lost=false,save=false;
    Words ops;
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
    bool read(PI reg,uint32_t &out) override {
        if (!edge()) return false;
        switch (reg) {
        case PI::engine: out=fault==Break::reset ? 1 : fault==Break::misread ? 0 : engine; break;
        case PI::idle: out=fault==Break::stuckBusy ? 2 : 0; break;
        case PI::dma: out=fault==Break::dirty && changes ? 4 : 0; break;
        case PI::size: out=first.hwcfg+(fault==Break::shrink && changes ? 1 : 0); break;
        case PI::irq: out=interrupts; break;
        case PI::control: out=control; break;
        case PI::scratch: out=scratch; break;
        }
        return true;
    }
    void append(uint32_t port,uint32_t value) {
        ++changes;
        if (save) { ops.push_back(port); ops.push_back(value); }
    }
    bool service(PS step) override {
        append(0,uint32_t(step));
        return edge();
    }
    bool write(PO reg,uint32_t value) override {
        append(uint32_t(reg),value);
        if (!edge()) return false;
        if (reg==PO::engine) engine=value;
        if (reg==PO::start) { assert(value==2 && starts==clears); ++starts; }
        if (reg==PO::clear) {
            assert(value==16 && (interrupts&value) && starts==clears+1);
            ++clears;
            if (fault!=Break::clearStuck) interrupts&=~value;
            if (fault!=Break::clearLost) control=0;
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
            if (fault!=Break::noCause) interrupts=16|(fault==Break::extra ? 4 : 0);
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
extern "C" unsigned nvgpu_sequence(const uint32_t *,unsigned,uint32_t *,unsigned);
#endif
void sequenceCase(orchard::firmware::Bytes image,bool both,unsigned busy,const Words &steps) {
    Chip chip;
    chip.busy=busy;
    chip.save=true;
    auto job=selected;
    job.preos=both;
    const auto result=chip.exercise(image,job);
    assert(result.state==PP::completed && result.transfer==di::Result::traceComplete &&
           chip.starts==chip.clears && chip.starts==(both ? 2u : 1u) && chip.polls==busy+chip.starts);
    comparedPorts+=chip.changes;
#ifdef ORCHARD_PMU_REFERENCE
    uint32_t nv[2048]{};
    const auto n=nvgpu_sequence(steps.data(),steps.size(),nv,2048);
    assert(n==chip.ops.size() && !std::memcmp(chip.ops.data(),nv,n*4));
#else
    assert(chip.ops.size()>steps.size()-2*chip.polls);
#endif
}

void sequenceInterruptions() {
    auto input=fixture(0,0,false,true,1);
    orchard::firmware::Bytes image{input.data(),input.size()};
    Chip base;
    assert(base.exercise(image).state==PP::completed && base.starts==2);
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
                       Break::shrink}) {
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
    for (unsigned i=0;i<7;++i) {
        Chip chip;
        auto request=selected;
        if (!i) request.issuedUs=0;
        if (i==1) request.issuedUs++;
        if (i==2) request.generation=0;
        if (i==3) request.hwcfg++;
        if (i==4) chip.control=16;
        if (i==5) chip.scratch=2;
        if (i==6) image.size=10;
        assert(chip.exercise(image,request).state==PP::refused && !chip.changes);
        ++faults;
    }
    std::printf("PPWR: %u port operations, %u interruptions, no hardware.\n",comparedPorts,faults);
}
