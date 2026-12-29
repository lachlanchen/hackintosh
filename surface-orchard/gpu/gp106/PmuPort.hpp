// SPDX-License-Identifier: MIT
#pragma once
#if defined(ORCHARD_COLD_COPY)
#include "ColdTicket.hpp"
#elif defined(ORCHARD_PMU_POST)
#if !defined(ORCHARD_PMU_DECODE) || !defined(ORCHARD_PMU_POLL) || !defined(ORCHARD_CAPACITY_ONLY) || \
    !defined(ORCHARD_INVENTORY_ONLY) || !defined(ORCHARD_ENGINE_PATHS) || defined(ORCHARD_COPY_CARD) || \
    defined(ORCHARD_BOARD_WINDOW) || (defined(ORCHARD_ROUTE_PROBE) != defined(ORCHARD_PMU_ROUTES))
#error "Post survey requires only the cold polling and inventory subsets"
#endif
#elif defined(ORCHARD_CAPACITY_ONLY)
#error "Not part of capacity qualification"
#endif
#if !defined(ORCHARD_PMU_PORT) || !defined(ORCHARD_PMU_SEQUENCE)
#error "Isolated PPWR adapter only"
#endif
#include "PmuSequence.hpp"
#include "FrameProbe.hpp"
#include "PCIState.hpp"
#include <IOKit/IOMapper.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <mach/task.h>
#include <kern/clock.h>

namespace orchard::pascal::pmu {
#ifdef ORCHARD_PMU_DECODE
// Single worker, from first PCI access through final readback. Keep a
// lost clock terminal, even before the controller's own timer starts.
class CommandBudget final {
    uint64_t start=0,last=0;
    bool lost=false;
public:
    bool observe(uint64_t ns) {
        if (!ns || ns<last || (start && ns-start>=8000000000ULL)) lost=true;
        if (lost) return false;
        if (!start) start=ns;
        last=ns;
        return true;
    }
    bool check() {
        uint64_t ticks=0,ns=0;
        clock_get_uptime(&ticks);
        absolutetime_to_nanoseconds(ticks,&ns);
        return observe(ns);
    }
#ifdef ORCHARD_PMU_POST
    uint64_t lastNs() const { return lost ? 0 : last; }
#endif
};
#endif

// Issued by a trusted in-kernel board owner for one power epoch. The
// approved, immutable ROM is never supplied by an application. Separately
// compare it against the board and validate all extents before writing.
struct Approval {
    uint64_t generation,ticket;
    firmware::Bytes image;
    uint32_t version,hwcfg;
    bool preos;
#ifdef ORCHARD_NESTED_PORT
    // A listed PRE_OS record is not permission to run or omit it.
    bool stoppedDevinitOnly=false;
#endif
};
class Authority {
public:
    // Pin the independently reviewed exact ROM, open PCI provider, mapper,
    // installed IRQ handler and both clock policies until retirement. Keep
    // separate IRQ mappings: none of this port's CPU maps may escape.
    virtual bool approval(Approval &)=0;
    virtual bool intact(const Approval &)=0;
    virtual bool separate(const volatile void *,size_t)=0;
    // Lock rechecks the ticket and returns the authoritative MC words.
    // It excludes retirement, policy changes and IRQ service until unlock.
    // One bus store at most per acquisition; no sleeping or PCI lookups.
    virtual Controls *lock(const Approval &)=0;
    virtual void unlock(Controls *)=0;
    virtual bool pause(unsigned us)=0;
protected:
    ~Authority()=default;
};

template<class Bus> class Port;
class PhysicalWords final {
    friend class Port<PhysicalWords>;
#ifdef ORCHARD_PMU_HOST
    template<class> friend class Host;
#endif
    static uint32_t read(const volatile uint32_t *p) {
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        const uint32_t value=*p;
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        return value;
    }
    static void write(volatile uint32_t *p,uint32_t value) {
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        *p=value;
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
    }
};

// One serialized worker. Even a successful return is not IRQ teardown,
// release of the board or permission for a second attempt.
template<class Bus>
class Port final : private Transport {
#ifdef ORCHARD_NESTED_POLL
    template<class> friend class Poll;
    uint8_t powerOffset=0;
    uint32_t powerHeader=0;

    Config pollingState() const {
        constexpr Config no{false,0xffff,-1};
        auto &p=d.pci;
        if (powerOffset<0x40 || powerOffset>0xf8 || (powerOffset&3) ||
            (powerHeader&255)!=1 || !alive() || p.isInactive()) return no;
        const auto vendor=p.configRead32(kIOPCIConfigVendorID);
        if (!alive() || vendor!=0x1c2010de) return no;
        const auto sub=p.configRead32(kIOPCIConfigSubSystemVendorID);
        if (!alive() || sub!=0x00241414) return no;
        const auto revision=p.configRead32(kIOPCIConfigRevisionID);
        if (!alive() || !endpoint(vendor,sub,revision,p.getBusNumber(),p.getDeviceNumber(),
                                  p.getFunctionNumber()) || !alive()) return no;
        const uint32_t pair=p.configRead32(kIOPCIConfigCommand);
        if (uint16_t(pair)!=lease.command || ((pair>>16)&0xf910)!=0x10 || !alive() ||
            p.configRead32(powerOffset)!=powerHeader || !alive() ||
            (p.configRead16(uint8_t(powerOffset+4))&0x8003) || !alive()) return no;
        return {true,uint16_t(pair),0};
    }
#endif
#ifdef ORCHARD_PMU_DECODE
    template<class> friend class Poll;
    CommandBudget *outer=nullptr;
#endif
    static constexpr unsigned romBytes=0x90000,block=4096;
    static constexpr uint32_t top=0x22000,xve=0x88000,rom=0x300000;
    static constexpr unsigned mcStall=0x140,mcNonstall=0x144;
    static_assert(page==0x10a000 && __BYTE_ORDER__==__ORDER_LITTLE_ENDIAN__);
    using Result=vbios::devinit::Result;
    using Word=volatile uint32_t;
    enum Slot : unsigned { mc,marker,shadow,program,total };
    frame::Device d;
    const frame::Lease lease;
    Authority &owner;
    Approval permit{};
    IODeviceMemory *bar=nullptr;
    IOMemoryMap *maps[total]{};
    Word *words[total]{};
    uint64_t started=0,issued=0,last=0;
    uint32_t initial=0;
    Controls expected{};
    bool used=false,failed=false,written=false,dropFailed=false;
    bool launched=false,completed=false;
public:
    Port(frame::Device device,frame::Lease l,Authority &a):d(device),lease(l),owner(a) {}
    Port(const Port &)=delete;
    Port &operator=(const Port &)=delete;
    [[nodiscard]] Receipt run();
private:
    Config state(uint64_t generation,uint32_t base) {
#include "BarState.inc"
    }
    bool fail() { failed=true; return false; }
    bool alive() const;
    bool current();
    bool guards(bool cold=false);
    // TOP is shared by the guard and the explicit firmware sample. A
    // single lost marker invalidates the boot, even between two samples.
    bool observeMarker(uint32_t value) {
        if (!detail::readable(value) || (value&~2u)!=initial) return fail();
        if (!(value&2u)) return !completed || fail();
        if (!launched) return fail();
        completed=true;
        return true;
    }
    bool open(Slot,uint32_t,bool);
    bool drop(Slot);
    bool match();
    bool prepare();
    bool enabled(uint32_t,uint32_t) const;
#ifdef ORCHARD_PMU_POLL
    bool pending(bool) const;
    bool boundary(bool);
#endif
    template<class Apply> bool locked(Apply);
    uint64_t now(uint64_t) override;
    bool controls(Controls &v) override {
        return locked([&](Controls &s) { v=s; return true; });
    }
    bool route(Route,uint32_t,uint32_t) override;
    bool read(Input,uint32_t &) override;
    bool write(Output,uint32_t) override;
#ifdef ORCHARD_NESTED_LOAD
    bool load(Output,uint32_t,uint32_t,uint32_t) override;
#endif
    bool delay(unsigned) override;
};

template<class Bus>
bool Port<Bus>::alive() const {
    return !failed && __atomic_load_n(&d.epoch,__ATOMIC_ACQUIRE)==lease.generation;
}

template<class Bus>
bool Port<Bus>::current() {
#ifdef ORCHARD_PMU_DECODE
    if (outer && !outer->check()) return fail();
#endif
    if (!alive() || !owner.intact(permit)) return fail();
    const auto config=state(lease.generation,lease.base);
    return (config.card && !config.power && config.command==lease.command &&
            owner.intact(permit) && alive()) || fail();
}

template<class Bus>
uint64_t Port<Bus>::now(uint64_t generation) {
    uint64_t ticks=0,nanos=0;
    clock_get_uptime(&ticks);
    absolutetime_to_nanoseconds(ticks,&nanos);
#ifdef ORCHARD_PMU_DECODE
    if (outer && !outer->observe(nanos)) {
        fail();
        return 0;
    }
#endif
    const auto us=nanos/1000;
    if (!us || generation!=lease.generation || us<last || !alive() ||
        (started && us-started>=7000000) || (issued && us-issued>=5000000)) {
        fail();
        return 0;
    }
    last=us;
    return us;
}

template<class Bus>
bool Port<Bus>::guards(bool cold) {
    if (!current() || !now(lease.generation) || Bus::read(words[mc])!=0x136000a1 ||
        !alive() || Bus::read(words[shadow]+0x50/4)!=0 || !alive()) return fail();
    const auto value=Bus::read(words[marker]+0x40c/4);
    return (observeMarker(value) && (!cold || !(value&2)) &&
            alive() && owner.intact(permit) && now(lease.generation)) || fail();
}

template<class Bus>
bool Port<Bus>::open(Slot s,uint32_t offset,bool writable) {
    if (!current() || maps[s]) return fail();
    const IOOptionBits mode=kIOMapInhibitCache|(writable ? 0u : unsigned(kIOMapReadOnly));
    auto *m=maps[s]=bar->createMappingInTask(kernel_task,0,kIOMapAnywhere|kIOMapUnique|mode,
                                            offset,block);
    if (!m || m->getAddressTask()!=kernel_task || m->getLength()!=block ||
        (m->getMapOptions()&(kIOMapReadOnly|kIOMapCacheMask))!=mode) return fail();
    IOByteCount length=0;
    if (m->getPhysicalSegment(0,&length,kIOMemoryMapperNone)!=lease.base+offset ||
        length!=block) return fail();
    const uintptr_t start=m->getVirtualAddress();
    auto apart=[&](const void *p,size_t size) {
        const auto other=reinterpret_cast<uintptr_t>(p);
        return other && other<=UINTPTR_MAX-size && (start<other ? other-start>=block : start-other>=size);
    };
    auto *addr=reinterpret_cast<Word *>(start);
    if (!start || start%block || start>UINTPTR_MAX-block ||
        !apart(this,sizeof(*this)) || !apart(permit.image.p,permit.image.size) ||
        !owner.separate(addr,block)) return fail();
    for (const auto *p:words) if (p==addr) return fail();
    words[s]=addr;
    return current();
}

template<class Bus>
bool Port<Bus>::drop(Slot s) {
    auto *&map=maps[s];
    if (!map) return true;
    words[s]=nullptr;
    const auto status=map->unmap();
    map->release();
    map=nullptr;
    if (status!=kIOReturnSuccess) dropFailed=true;
    return !dropFailed;
}

template<class Bus>
bool Port<Bus>::match() {
    // Reuse the fourth CPU window. No ROM page is ever writable or
    // retained while the PPWR page is mapped. No change to XVE shadowing.
    for (unsigned off=0;off<romBytes;off+=block) {
        if (!guards(true) || !open(program,rom+off,false)) return false;
        for (unsigned i=0;i<block;i+=4) {
            if (!(i%128) && (!guards(true) || last-started>=2000000)) return false;
            uint32_t value=0;
            __builtin_memcpy(&value,permit.image.p+off+i,sizeof(value));
            if (Bus::read(words[program]+i/4)!=value) return false;
        }
        if (!drop(program) || !guards(true)) return false;
    }
    return true;
}

template<class Bus>
bool Port<Bus>::prepare() {
    if (!lease.valid() || !alive() || !owner.approval(permit) || !permit.ticket ||
        permit.generation!=lease.generation || !permit.image.p || permit.image.size!=romBytes ||
        !permit.version || permit.version==UINT32_MAX || !detail::readable(permit.hwcfg) || !current()) return false;
    started=now(lease.generation);
    vbios::Layout layout{};
    vbios::devinit::Plan plan{};
    if (!started || vbios::inspect(permit.image,layout)!=vbios::Result::layoutOnly ||
        layout.primary.offset || layout.version!=permit.version ||
#ifdef ORCHARD_NESTED_PORT
        !permit.stoppedDevinitOnly || permit.preos || !layout.preos.code.bytes ||
#else
        bool(layout.preos.code.bytes)!=permit.preos ||
#endif
        vbios::devinit::size(permit.image,permit.hwcfg,permit.preos,plan)!=Result::fits ||
        !open(mc,0,true) || Bus::read(words[mc])!=0x136000a1 ||
        !open(marker,top,false)) return false;
    initial=Bus::read(words[marker]+0x40c/4);
    return detail::readable(initial) && !(initial&2) && open(shadow,xve,false) && match() && last-started<2000000 &&
           open(program,page,true) && guards(true) &&
           Bus::read(words[program]+uint32_t(Field::capacity)/4)==permit.hwcfg && guards(true);
}

template<class Bus>
bool Port<Bus>::read(Input reg,uint32_t &out) {
    if (!guards()) return false;
    const auto key=uint32_t(reg);
    if (reg==Input::scratch) {
        out=Bus::read(words[marker]+(key-top)/4);
        if (!observeMarker(out)) return false;
    }
    else if (key>=page && key<page+block && !(key&3))
        out=Bus::read(words[program]+(key-page)/4);
    else return fail();
    return (detail::readable(out) && alive() && owner.intact(permit)) || fail();
}

template<class Bus>
bool Port<Bus>::write(Output reg,uint32_t value) {
    const auto key=uint32_t(reg);
    if (key<page || key>=page+block || (key&3) || !expected.generation) return fail();
    return locked([&](Controls &) {
#ifdef ORCHARD_PMU_POLL
        const bool clearing=reg==Output::clear;
        if ((clearing && value!=delivery::halt) || !pending(clearing) ||
            !now(lease.generation)) return false;
#endif
        written=true;
        Bus::write(words[program]+(key-page)/4,value);
        if (reg==Output::start) launched=true;
        return true;
    });
}

#ifdef ORCHARD_NESTED_LOAD
template<class Bus>
bool Port<Bus>::load(Output reg,uint32_t value,uint32_t hwcfg,uint32_t scratch) {
    if ((reg!=Output::instruction && reg!=Output::data) || !issued || launched || completed ||
        !permit.stoppedDevinitOnly || permit.preos || hwcfg!=permit.hwcfg || scratch!=initial ||
        !write(reg,value)) return fail();
    // write() just took a full PCI + MC snapshot. Read size directly,
    // recheck decode, D0, BAR and marker before control, then use the
    // final full guard's TOP read for scratch. No cached register values.
    auto owned=[&]() {
        return alive() && owner.intact(permit) && now(lease.generation) &&
               !d.owner.isInactive() && !d.pci.isInactive() && !d.mapper.isInactive() &&
               d.owner.getProvider()==&d.pci && alive();
    };
    if (!owned() || Bus::read(words[program]+(uint32_t(Input::size)-page)/4)!=hwcfg ||
        !owned()) return fail();
    const uint32_t pair=d.pci.configRead32(kIOPCIConfigCommand);
    return (uint16_t(pair)==lease.command && ((pair>>16)&0xf918)==0x10 &&
            alive() && d.pci.configRead32(powerOffset)==powerHeader &&
            alive() && !(d.pci.configRead16(uint8_t(powerOffset+4))&0x8003) &&
            alive() && d.pci.configRead32(kIOPCIConfigBaseAddress0)==lease.base && owned() &&
            Bus::read(words[mc])==0x136000a1 && alive() &&
            Bus::read(words[shadow]+0x50/4)==0 && alive() &&
            Bus::read(words[marker]+0x40c/4)==scratch && owned() &&
            Bus::read(words[program]+(uint32_t(Input::control)-page)/4)==0 &&
            owned() && guards(true)) || fail();
}
#endif

template<class Bus>
bool Port<Bus>::enabled(uint32_t a,uint32_t b) const {
    return alive() && detail::readable(a) && detail::readable(b) &&
           Bus::read(words[mc]+mcStall/4)==a && alive() &&
           Bus::read(words[mc]+mcNonstall/4)==b && alive();
}

#ifdef ORCHARD_PMU_POLL
// No interrupt source: check the controller latch while holding the
// board gate. Only the already verified HALT may precede its own clear.
template<class Bus>
bool Port<Bus>::pending(bool clearing) const {
    auto stable=[&] {
        return alive() && Bus::read(words[mc]+0x104/4)==0 &&
               alive() && Bus::read(words[mc]+0x100/4)==(clearing ? pmuUnit : 0) && alive();
    };
    if (!clearing) return stable();
    auto word=[&](Input input) {
        return Bus::read(words[program]+(uint32_t(input)-page)/4);
    };
    return stable() && word(Input::irq)==delivery::halt && alive() &&
           word(Input::mask)==delivery::enabled && alive() &&
           word(Input::destination)==delivery::destination && alive() &&
           word(Input::control)==delivery::halt && alive() &&
           !(word(Input::externalStatus)&delivery::externalValid) && alive() &&
           Bus::read(words[marker]+0x40c/4)==(initial|2u) && stable();
}

template<class Bus>
bool Port<Bus>::boundary(bool done) {
    if (done && (!route(Route::disableStall,pmuUnit,0) ||
                 !write(Output::clearMask,UINT32_MAX))) return false;
    uint32_t word=0;
    return read(Input::mask,word) && !word && read(Input::irq,word) && !word &&
        read(Input::externalStatus,word) && !(word&delivery::externalValid) &&
        locked([&](Controls &s) { return !s.stall && !s.nonstall && pending(false); });
}
#endif

template<class Bus>
template<class Apply>
bool Port<Bus>::locked(Apply apply) {
    if (!guards()) return false;
    auto *shadowWords=owner.lock(permit);
    if (!shadowWords) return fail();
    auto &s=*shadowWords;
    // Matching the hardware alone misses a simultaneous change to the
    // handler's saved state. Only this worker can advance the shadow.
    const bool current=!expected.generation ||
        (s.stall==expected.stall && s.nonstall==expected.nonstall &&
         s.subsystem==expected.subsystem && s.block==expected.block);
    const bool ok=current && s.generation==lease.generation && now(lease.generation) &&
                  enabled(s.stall,s.nonstall) && now(lease.generation) && apply(s);
    if (ok) expected=s;
    owner.unlock(shadowWords);
    return (ok && guards()) || fail();
}

template<class Bus>
bool Port<Bus>::route(Route alias,uint32_t before,uint32_t after) {
    const bool nonstall=alias==Route::disableNonstall;
    const bool enable=alias==Route::enableStall;
    if (!expected.generation || !(nonstall || enable || alias==Route::disableStall) ||
        after!=(enable ? before|pmuUnit : before&~pmuUnit)) return fail();
    return locked([&](Controls &s) {
        auto &old=nonstall ? s.nonstall : s.stall;
        if (old!=before) return false;
#ifdef ORCHARD_PMU_POLL
        if (!pending(false) || !now(lease.generation)) return false;
#endif
        written=true;
        Bus::write(words[mc]+uint32_t(alias)/4,pmuUnit);
        if (!enabled(nonstall ? s.stall : after,nonstall ? after : s.nonstall)) return false;
        old=after;
        return true;
    });
}

template<class Bus>
bool Port<Bus>::delay(unsigned us) {
    return ((us==1 || us==10 || us==100) && guards() && owner.pause(us) && guards()) || fail();
}

template<class Bus>
Receipt Port<Bus>::run() {
    Receipt result{Progress::refused,Result::stale};
    if (__atomic_exchange_n(&used,true,__ATOMIC_ACQ_REL)) return result;
    if (prepare()
#ifdef ORCHARD_PMU_POLL
        && boundary(false)
#endif
    ) {
        Sequence sequence;
        issued=last;
#ifdef ORCHARD_NESTED_PORT
        const Request request{lease.generation,issued,permit.hwcfg,permit.preos};
        result=sequence.runStopped(*this,permit.image,request);
#else
        result=sequence.run(*this,permit.image,{lease.generation,issued,permit.hwcfg,permit.preos});
#endif
#ifdef ORCHARD_PMU_POLL
        if (result.state==Progress::completed && !boundary(true))
            result={Progress::isolated,Result::badReceipt};
#endif
        if (result.state==Progress::completed && (!guards() ||
            Bus::read(words[marker]+0x40c/4)!=(initial|2u) || !guards()))
            result={Progress::isolated,Result::badReceipt};
    }
    // CPU windows only. Do not touch the IRQ owner's mappings, change
    // decode or undo an ambiguous write, even when a map fails to drop.
    // A ROM page may already have failed to unmap during comparison.
    // Releasing the other pages must not erase that failure.
    for (unsigned i=total;i;--i) (void)drop(Slot(i-1));
    if (dropFailed || (written && (result.state!=Progress::completed || !current())))
        return {Progress::isolated,result.state==Progress::isolated ? result.transfer : Result::badReceipt};
    return result;
}
}
