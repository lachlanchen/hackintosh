// SPDX-License-Identifier: MIT
#include "FalconBoot.hpp"
#include "StatusWord.hpp"

namespace orchard::pascal::frame::acr {
namespace {
using namespace firmware::sec2boot;
constexpr uint64_t prepareUs=100000, bindUs=10000, haltUs=2000000;
constexpr uint32_t haltIRQ=16, bindIRQ=8;

uint32_t word(const uint8_t *b) {
    return uint32_t(b[0]) | uint32_t(b[1])<<8 | uint32_t(b[2])<<16 | uint32_t(b[3])<<24;
}

template<unsigned N>
bool sameWords(const uint8_t *bytes,const uint32_t (&words)[N]) {
    for (unsigned i=0;i<N;++i) if (word(bytes+4*i)!=words[i]) return false;
    return true;
}

// Independently check the generated DMA references. Only a board owner
// holding the immutable, hash-qualified inputs can authorize the contents.
bool describes(const firmware::Bootstrap &image,const Layout &layout) {
    const auto &bank=layout.banks;
    if (!bank.valid() || image.sec2Start!=0xfd00 || image.pmuStart!=0x10000) return false;
    constexpr uint32_t loadData=10496;
    const auto good=[](const uint8_t *p,uint64_t va,uint32_t data,uint32_t n) {
        const auto src=va+data;
        const uint32_t expected[]={0,0,0,0,0,0,0,0,1,uint32_t(va),uint32_t(va>>32),
            0,256,256,data-256,0,uint32_t(src),uint32_t(src>>32),n};
        static_assert(sizeof(expected)==sizeof(image.sec2Dmem) &&
                      sizeof(expected)==sizeof(image.pmuDmem));
        return sameWords(p,expected);
    };
    const auto base=bank.shadowStart;
    const uint32_t regions[]={1,0,0,2,uint32_t((base+firmware::Plan::bankBytes)>>8),
        uint32_t((base+bank.allocationBytes)>>8),1,15,12,2,uint32_t(base>>8),0,0,0,0,0,0,0};
    return good(image.sec2Dmem,layout.images.loadVA,loadData,4096) &&
        good(image.pmuDmem,layout.images.unloadVA,2560,256) &&
        sameWords(image.loadPages+loadData+528,regions);
}
}

bool BootstrapEngine::fail() {
    if (phase_==State::unloaded) return false;
    if (claimed_) space_.cancel();
    phase_=touched_ ? State::isolated : State::refused;
    return false;
}

void BootstrapEngine::cancel() {
    if (phase_!=State::unloaded) fail();
}

Access BootstrapEngine::access() const {
    return {unit_,attempt_.reset,attempt_.domain,
            {attempt_.generation,attempt_.ticket,now_,deadline_}};
}

bool BootstrapEngine::current() {
    Stamp now{};
    if (space_.phase_!=Space::Phase::binding || !port_.owned(access(),now) ||
        space_.phase_!=Space::Phase::binding || now.generation!=attempt_.generation ||
        now.us<now_ || now.us>=deadline_) return false;
    now_=now.us;
    return true;
}

bool BootstrapEngine::read(Status reg,uint32_t &value) {
    return current() && port_.read(access(),reg,value) && mmio::readable(value) && current();
}

bool BootstrapEngine::write(Command reg,uint32_t value) {
    if (!current()) return false;
    touched_=true;
    return port_.write(access(),reg,value) && current();
}

bool BootstrapEngine::mask(Status src,Command dst,uint32_t bits,uint32_t value) {
    uint32_t old;
    return read(src,old) && write(dst,(old&~bits)|value);
}

bool BootstrapEngine::ready() {
    uint32_t size,debug,scrub,irq,control;
    const bool load=unit_==Unit::sec2;
    return read(Status::size,size) && size==attempt_.hwcfg &&
        (size&511)>=(load ? 41u : 10u) && ((size>>9)&511)>=(load ? 16u : 1u) &&
        read(load ? Status::sec2Debug : Status::pmuDebug,debug) && !(debug&0x100000) &&
        read(Status::scrub,scrub) && !(scrub&6) &&
        read(Status::control,control) && !(control&0x12) &&
        read(Status::irq,irq) && !(irq&(bindIRQ|haltIRQ));
}

bool BootstrapEngine::begin(const Backing &b,const Attempt &a,Unit unit) {
    if (!space_.same(b) || b.generation!=a.generation || b.ticket!=a.ticket ||
        b.domain!=a.domain || a.reset<=attempt_.reset || !a.issuedUs || a.issuedUs<now_ ||
        a.issuedUs>UINT64_MAX-3*prepareUs-2*bindUs-haltUs || !describes(image_,space_.layout_))
        return fail();
    unit_=unit;
    attempt_=a;
    now_=a.issuedUs;
    deadline_=now_+prepareUs;
    steps_=0;
    claimed_=true;
    space_.phase_=Space::Phase::binding;
    if (!port_.claim(unit_,attempt_,space_.layout_,image_) || !current() || !ready() ||
        !bind()) return fail();
    deadline_=now_+bindUs;
    phase_=State::bind;
    return true;
}

bool BootstrapEngine::load(const Backing &b,const Attempt &a) {
    ControllerTurn turn(busy_);
    if (!turn || phase_!=State::idle || space_.phase_!=Space::Phase::confirmed) return fail();
    return begin(b,a,Unit::sec2);
}

bool BootstrapEngine::unload(const Backing &b,const Attempt &a) {
    // Before starting the service or after a fully handed-off session.
    // A timeout during service is never authorization to unload.
    ControllerTurn turn(busy_);
    if (!turn || !((phase_==State::loaded && space_.phase_==Space::Phase::binding) ||
          (phase_==State::service && space_.phase_==Space::Phase::placed))) return fail();
    return begin(b,a,Unit::pmu);
}

bool BootstrapEngine::bind() {
    const auto base=space_.layout_.instance.offset;
    if (!base || base%page || base>=vaLimit || !mask(Status::context,Command::context,1,1)) return false;
    const auto pointer=0x40000000u|uint32_t(base>>12);
    if (unit_==Unit::sec2) {
        return mask(Status::index,Command::index,7,0) && write(Command::sec2Instance,pointer) &&
            mask(Status::interface,Command::interface,0x10000,0x10000) &&
            mask(Status::request,Command::request,8,8);
    }
    return write(Command::ucode,4) && write(Command::virt,0) &&
           write(Command::video,4) && write(Command::coherent,5) && write(Command::noncoherent,6) &&
           mask(Status::interface,Command::interface,0x10000,0x10000) && write(Command::pmuInstance,pointer);
}

bool BootstrapEngine::instruction(unsigned block) {
    const bool sec=unit_==Unit::sec2;
    const auto address=sec ? image_.sec2Start : image_.pmuStart;
    const auto *p=(sec ? image_.sec2Boot : image_.pmuBoot)+block*256;
    static_assert(sizeof(image_.sec2Boot)==512 && sizeof(image_.pmuBoot)==512);
    // IMEM is physically top-aligned, but its tags are virtual.
    const auto base=((attempt_.hwcfg&511)-2)*256;
    if (!block && !write(Command::instructionMode,0x1000000|base)) return false;
    if (!write(Command::tag,(address>>8)+block)) return false;
    for (unsigned i=0;i<256;i+=4) if (!write(Command::instruction,word(p+i))) return false;
    return true;
}

bool BootstrapEngine::descriptor() {
    const auto *p=unit_==Unit::sec2 ? image_.sec2Dmem : image_.pmuDmem;
    if (!write(Command::dataMode,0x1000000)) return false;
    for (unsigned i=0;i<sizeof(image_.sec2Dmem);i+=4)
        if (!write(Command::data,word(p+i))) return false;
    return true;
}

bool BootstrapEngine::halt() {
    uint32_t control,mailbox,detail,irq,repeat;
    if (!read(Status::control,control)) return false;
    if (!(control&0x10)) return true;
    const bool unload=unit_==Unit::pmu;
    if (!read(Status::mailbox,mailbox) || !read(Status::detail,detail) ||
        !read(Status::irq,irq) || !(irq&haltIRQ) || !read(Status::mailbox,repeat) ||
        repeat!=mailbox || !read(Status::control,control) || !(control&0x10)) return false;
    report_={now_-launched_,mailbox,true};
    if (!reportMatches(report_,unload) || !write(Command::clear,haltIRQ) ||
        !read(Status::irq,irq) || (irq&haltIRQ)) return false;
    if (unload) {
        phase_=State::unloaded;
        space_.cancel();
    } else {
        phase_=State::region;
        deadline_=now_+prepareUs;
    }
    return true;
}

bool BootstrapEngine::transition() {
    uint32_t v;
    switch (phase_) {
    case State::bind:
        if (unit_==Unit::sec2) {
            if (!read(Status::irq,v)) return false;
            if (!(v&bindIRQ)) return true;
        }
        if (!read(Status::binding,v)) return false;
        if ((v&0x7000)!=0x5000) return true;
        if (!write(Command::clear,bindIRQ) || !mask(Status::ack,Command::ack,2,2)) return false;
        deadline_=now_+bindUs;
        phase_=State::switchContext;
        return true;
    case State::switchContext:
        if (!read(Status::binding,v)) return false;
        if (v&0x7000) return true;
        deadline_=now_+prepareUs;
        phase_=State::codeFirst;
        return true;
    case State::codeFirst:
        if (!instruction(0)) return false;
        phase_=State::codeSecond;
        return true;
    case State::codeSecond:
        if (!instruction(1)) return false;
        phase_=State::descriptor;
        return true;
    case State::descriptor:
        if (!descriptor()) return false;
        phase_=State::launch;
        return true;
    case State::launch:
        if (!ready() || !write(Command::mailbox,0xcafebeef) ||
            !write(Command::vector,unit_==Unit::sec2 ? image_.sec2Start : image_.pmuStart) ||
            !read(Status::mailbox,v) || v!=0xcafebeef) return false;
        launched_=now_;
        if (!write(Command::control,2)) return false;
        deadline_=launched_+haltUs;
        phase_=State::awaitHalt;
        return true;
    case State::awaitHalt:
        return halt();
    case State::region: {
        uint32_t a,b;
        if (!current() || !port_.protectedRegion(access(),start_,limit_) || !current() ||
            !regionMatches(space_.layout_.banks,start_,limit_) ||
            !port_.protectedRegion(access(),a,b) || !current() || a!=start_ || b!=limit_)
            return false;
        phase_=State::loaded;
        return true;
    }
    default: return false;
    }
}

bool BootstrapEngine::step(const Backing &b) {
    if (phase_==State::unloaded) return false;
    ControllerTurn turn(busy_);
    if (!turn || !claimed_ || !space_.same(b) || steps_>=32768 || !current()) return fail();
    ++steps_;
    return transition() || fail();
}

bool BootstrapEngine::service(const Backing &b,Window window,Queues q) {
    // No SEC2 queue reads until the service has a dedicated event owner.
    uint32_t control;
    ControllerTurn turn(busy_);
    if (!turn || phase_!=State::loaded || !space_.same(b) || !validQueues(q,window) ||
        !write(Command::clearMask,UINT32_MAX) || !current() ||
        !port_.allowServiceEvents(access()) || !current() ||
        !read(Status::control,control) || !(control&0x10) ||
        !write((control&0x40) ? Command::alias : Command::control,2)) return fail();
    const firmware::sec2boot::Lease l{{b.generation,now_},b.ticket,space_.layout_.banks,
                                     report_,start_,limit_,window,q};
    space_.phase_=Space::Phase::confirmed;
    if (!space_.start(b,l)) return fail();
    phase_=State::service;
    return true;
}
}
