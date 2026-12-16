// SPDX-License-Identifier: MIT
#include "PmuSequence.hpp"

namespace orchard::pascal::pmu {
namespace {
namespace di=vbios::devinit;
constexpr uint32_t halt=16,complete=2,run=2;
constexpr uint64_t budgetUs=5000000;

class Session final : public di::Recorder {
    Transport &port;
    const Request job;
    uint64_t last;
    unsigned starts=0,finishes=0;
    bool modified=false;

    bool live() {
        const uint64_t t=port.now(job.generation);
        if (t<last || t-job.issuedUs>=budgetUs) return false;
        last=t;
        return true;
    }
    bool read(Input reg,uint32_t &value) {
        return live() && port.read(reg,value) && value!=UINT32_MAX && live();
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
    bool service(Service action) {
        if (!live()) return false;
        modified=true;
        return port.service(action) && live();
    }
    bool delay(unsigned us) {
        if (!live()) return false;
        const auto before=last;
        return port.delay(us) && live() && last-before>=us;
    }
    bool sample(di::Sample &out) {
        uint32_t hwcfg=0,control=0,scratch=0;
        if (!read(Input::size,hwcfg) || hwcfg!=job.hwcfg ||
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
    bool reset() {
        // GP106 engine reset is active high. Require the readback at
        // each edge, then both scrubbing checks from the Falcon owner.
        if (!idle() || !ready() || !service(Service::mask) ||
            !write(Output::engine,resetOn) || !equals(Input::engine,resetOn) ||
            !write(Output::engine,resetOff) || !equals(Input::engine,resetOff) ||
            !service(Service::subsystemClock) || !service(Service::blockClock) ||
            !scrubbed() || !idle() || !service(Service::unmask) || !scrubbed()) return false;
        return ready();
    }
    bool launch(uint32_t entry) {
        if (!ready() || !write(Output::dma,0) || !write(Output::vector,entry) ||
            !write(Output::start,run)) return false;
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
        return perform(op) && sample(next);
    }
public:
    Session(Transport &p,Request r):port(p),job(r),last(r.issuedUs) {}
    Receipt execute(firmware::Bytes bytes) {
        di::Sample initial{};
        if (!job.issuedUs || !job.generation || !ready() || !sample(initial))
            return {Progress::refused,di::Result::stale};
        auto rc=di::replay(bytes,job.preos,initial,*this);
        if (rc==di::Result::traceComplete) {
            if (finishes==(job.preos ? 2u : 1u) && idle() && ready())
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
}
