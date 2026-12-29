// SPDX-License-Identifier: MIT
#include "PmuSequence.hpp"

namespace orchard::pascal::pmu {
namespace {
namespace di=vbios::devinit;
using namespace delivery;
constexpr uint32_t complete=2,run=2;
constexpr uint64_t budgetUs=5000000;

class Session final : public di::Recorder {
    Transport &port;
    const Request job;
    uint64_t last;
    unsigned starts=0,finishes=0;
    bool modified=false;
#ifdef ORCHARD_NESTED_LOAD
    bool stoppedLoad=false;
#endif
    Controls owner{};

    bool live() {
        const uint64_t t=port.now(job.generation);
        if (t<last || t-job.issuedUs>=budgetUs) return false;
        last=t;
        return true;
    }
    bool read(Input reg,uint32_t &value) {
        // A failed read can have zero busy bits or a plausible HALT bit.
        // Apply the board sampler's check before interpreting any field.
        if (!live() || !port.read(reg,value) || !detail::readable(value) || !live()) return false;
        if (reg!=Input::irq) return true;
        uint32_t status=0;
        return !(value&unexpected) && port.read(Input::externalStatus,status) &&
               detail::readable(status) && !(status&externalValid) && live();
    }
    bool equals(Input reg,uint32_t value) {
        uint32_t actual=0;
        return read(reg,actual) && actual==value;
    }
    bool write(Output reg,uint32_t value) {
        if (!live()) return false;
        modified=true;
        return port.write(reg,value) && live();
    }
    bool claimed() {
        auto known=[](Clock c) { return c==Clock::production || c==Clock::leave; };
        return live() && port.controls(owner) && live() && owner.generation==job.generation &&
               detail::readable(owner.stall) && detail::readable(owner.nonstall) &&
               known(owner.subsystem) && known(owner.block) && !((owner.stall|owner.nonstall)&pmuUnit);
    }
    bool held() {
        Controls check{};
        return live() && port.controls(check) && live() && check.generation==job.generation &&
               check.stall==owner.stall && check.nonstall==owner.nonstall &&
               check.subsystem==owner.subsystem && check.block==owner.block;
    }
    bool route(Route alias) {
        if (!held()) return false;
        auto &word=alias==Route::disableNonstall ? owner.nonstall : owner.stall;
        const uint32_t next=alias==Route::enableStall ? word|pmuUnit : word&~pmuUnit;
        modified=true;
        if (!port.route(alias,word,next)) return false;
        word=next;
        return held();
    }
    bool interrupt(bool on) {
        // Even the enable path first closes both delivery paths and the
        // Falcon mask. Open the stalling route only after readback.
        if (!route(Route::disableStall) || !route(Route::disableNonstall) ||
            !write(Output::clearMask,UINT32_MAX) || !equals(Input::mask,0)) return false;
        return !on || (write(Output::setMask,enabled) && write(Output::destination,destination) &&
               equals(Input::mask,enabled) && equals(Input::destination,destination) &&
               route(Route::enableStall));
    }
    bool clocks() {
        if (!held()) return false;
        if (owner.subsystem==Clock::production &&
            (!write(Output::slcg0,0x20008) || !write(Output::slcg1,0x4000) ||
             !write(Output::slcg2,0))) return false;
        if (!held()) return false;
        return (owner.block==Clock::leave || write(Output::blcg,0x45)) && held();
    }
    bool delay(unsigned us) {
        if (!live()) return false;
        const auto before=last;
        return port.delay(us) && live() && last-before>=us;
    }
    bool sample(di::Sample &out) {
        uint32_t hwcfg=0,control=0,scratch=0,irq=0;
        if ((starts!=finishes && !read(Input::irq,irq)) ||
            !read(Input::size,hwcfg) || hwcfg!=job.hwcfg ||
            !read(Input::control,control) || !read(Input::scratch,scratch)) return false;
        out={job.generation,last,hwcfg,control,scratch};
        return true;
    }
    bool settled(Input reg,uint32_t busy,unsigned limit,unsigned interval) {
        if (!live()) return false;
        const auto before=last;
        for (unsigned i=0;i<limit;++i) {
            uint32_t word=0;
            if (!read(reg,word) || last-before>=uint64_t(limit)*interval) return false;
            if (!(word&busy)) return true;
            if (i+1==limit || !delay(interval)) return false;
        }
        return false;
    }
    bool scrubbed() { return settled(Input::dma,scrub,100,10); }
    bool idle() { return settled(Input::idle,0xffff,2000,100); }

    bool ready() {
        uint32_t irq=0,marker=0,dma=0;
        return finishes==starts && equals(Input::engine,resetOff) &&
               read(Input::dma,dma) && !(dma&scrub) &&
               equals(Input::size,job.hwcfg) && equals(Input::control,0) &&
               read(Input::irq,irq) && !(irq&halt) && read(Input::scratch,marker) &&
               (marker&complete)==(finishes ? complete : 0u);
    }
#ifdef ORCHARD_GP106_NESTED
    enum class Entry { ordinary, stopped, confirmed };
    Entry origin=Entry::ordinary;
    uint32_t originalScratch=0;

    // CPUCTL.HALT_INTR and IRQSTAT.HALT are distinct. Only an idle,
    // isolated device can enter this path. Recheck across mask changes.
    bool stopped() {
        constexpr uint32_t geometry=0x1ffu|(0x1ffu<<9);
        return !starts && !finishes && (job.hwcfg&geometry)==(256u|(256u<<9)) &&
               held() && equals(Input::engine,resetOff) && equals(Input::dma,0) &&
               equals(Input::idle,0) && equals(Input::size,job.hwcfg) &&
               equals(Input::mask,0) && equals(Input::externalStatus,0) &&
               equals(Input::control,halt) && equals(Input::irq,0) &&
               equals(Input::scratch,originalScratch) &&
               equals(Input::irq,0) && equals(Input::control,halt) &&
               equals(Input::externalStatus,0) && equals(Input::mask,0) &&
               equals(Input::size,job.hwcfg) && equals(Input::idle,0) &&
               equals(Input::dma,0) && equals(Input::engine,resetOff) && held();
    }
#endif
    bool reset() {
        // GP106 engine reset is active high. Require the readback at
        // each edge, then both scrubbing checks from the Falcon owner.
#ifdef ORCHARD_GP106_NESTED
        if (origin==Entry::confirmed) {
            // The DEVINIT recorder's first step accounts for the pulse
            // already completed. Do not pulse again or synthesize CPUCTL.
            origin=Entry::ordinary;
            return !starts && !finishes && held() && ready() &&
                   equals(Input::mask,enabled) && equals(Input::destination,destination) &&
                   equals(Input::externalStatus,0) && equals(Input::irq,0) &&
                   equals(Input::idle,0) && equals(Input::dma,0) &&
                   equals(Input::scratch,originalScratch) && equals(Input::control,0) && held();
        }
        if (origin==Entry::stopped) {
            if (!stopped() || !interrupt(false) || !stopped()) return false;
        } else
#endif
        if (!idle() || !ready() || !interrupt(false)) return false;
        if (!write(Output::engine,resetOn) || !equals(Input::engine,resetOn) ||
            !write(Output::engine,resetOff) || !equals(Input::engine,resetOff) ||
            !clocks() || !scrubbed() || !idle() || !interrupt(true) || !scrubbed()) return false;
        return held() && ready();
    }
    bool launch(uint32_t entry) {
        if (!held() || !ready() || !equals(Input::mask,enabled) ||
            !equals(Input::destination,destination) || !write(Output::dma,0) || !write(Output::vector,entry) ||
            !ready() || !write(Output::start,run)) return false;
        ++starts;
        return true;
    }
    bool clear() {
        uint32_t v=0;
        // Clear only the observed halt bit; do not echo unrelated causes.
        if (starts!=finishes+1 || !read(Input::control,v) || !(v&halt) ||
            !read(Input::scratch,v) || !(v&complete) || !read(Input::irq,v) || !(v&halt) ||
            !write(Output::clear,halt) || !settled(Input::irq,halt,1000,1)) return false;
        ++finishes;
        return true;
    }
    bool perform(di::Operation op) {
        using S=di::Step;
        switch (op.step) {
        case S::reset: return reset();
        case S::instructionMode: return write(Output::instructionMode,op.value);
        case S::tag: return write(Output::tag,op.value);
        case S::instruction: return write(Output::instruction,op.value);
        case S::dataMode: return write(Output::dataMode,op.value);
        case S::data: return write(Output::data,op.value);
        case S::vector: return launch(op.value);
        case S::poll: return delay(op.value);
        case S::clearHalt: return clear();
        }
        return false;
    }
    bool record(di::Operation op,di::Sample &next) override {
#ifdef ORCHARD_NESTED_LOAD
        using S=di::Step;
        if (stoppedLoad && (op.step==S::instruction || op.step==S::data)) {
            if (starts || finishes || !live()) return false;
            modified=true;
            const auto dest=op.step==S::instruction ? Output::instruction : Output::data;
            if (!port.load(dest,op.value,job.hwcfg,originalScratch) || !live()) return false;
            // load compared all three observed words for exact equality.
            next={job.generation,last,job.hwcfg,0,originalScratch};
            return true;
        }
#endif
        return perform(op) && sample(next);
    }
public:
    Session(Transport &p,Request r):port(p),job(r),last(r.issuedUs) {}
#ifdef ORCHARD_GP106_NESTED
    Receipt fromStopped(firmware::Bytes bytes) {
        origin=Entry::stopped;
        return execute(bytes);
    }
#endif
    Receipt execute(firmware::Bytes bytes) {
        di::Sample initial{};
#ifdef ORCHARD_GP106_NESTED
        if (origin==Entry::stopped) {
            // Verify the complete immutable input before changing any route.
            // A second validation in replay uses the measured post-reset state.
            di::Plan plan{};
            const auto fit=di::size(bytes,job.hwcfg,job.preos,plan);
            if (fit!=di::Result::fits) return {Progress::refused,fit};
            if (!job.issuedUs || !job.generation || !claimed() ||
                !read(Input::scratch,originalScratch) || (originalScratch&complete) ||
                !reset() || !sample(initial) || initial.control || initial.scratch!=originalScratch)
                return {modified ? Progress::isolated : Progress::refused,di::Result::stale};
            origin=Entry::confirmed;
#ifdef ORCHARD_NESTED_LOAD
            stoppedLoad=!job.preos;
#endif
        } else
#endif
        if (!job.issuedUs || !job.generation || !claimed() || !equals(Input::mask,0) ||
            !ready() || !sample(initial))
            return {Progress::refused,di::Result::stale};
        auto rc=di::replay(bytes,job.preos,initial,*this);
        if (rc==di::Result::traceComplete) {
            if (finishes==(job.preos ? 2u : 1u) && idle() && ready() && held() &&
                equals(Input::mask,enabled) && equals(Input::destination,destination))
                return {Progress::completed,rc};
            rc=di::Result::badReceipt;
        }
        return {modified ? Progress::isolated : Progress::refused,rc};
    }
};
}

Receipt Sequence::run(Transport &port,firmware::Bytes bytes,const Request &request) {
    if (__atomic_exchange_n(&consumed_,true,__ATOMIC_ACQ_REL))
        return {Progress::refused,di::Result::stale};
    Session session(port,request);
    return session.execute(bytes);
}
#ifdef ORCHARD_GP106_NESTED
Receipt Sequence::runStopped(Transport &port,firmware::Bytes bytes,const Request &request) {
    if (__atomic_exchange_n(&consumed_,true,__ATOMIC_ACQ_REL))
        return {Progress::refused,di::Result::stale};
    Session session(port,request);
    return session.fromStopped(bytes);
}
#endif
}
