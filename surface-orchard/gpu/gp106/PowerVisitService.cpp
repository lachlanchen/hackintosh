// SPDX-License-Identifier: MIT
#include "PowerVisitService.hpp"
#include <kern/clock.h>
#ifdef KERNEL
#include "MapperSession.hpp"
#include <IOKit/IOLib.h>
#include <IOKit/IOWorkLoop.h>
OSDefineMetaClassAndStructors(OrchardGP106PowerVisit,IOService)
#endif

static uint64_t visitTime() {
    uint64_t ticks=0,ns=0;
    clock_get_uptime(&ticks);
    absolutetime_to_nanoseconds(ticks,&ns);
    return ns;
}

orchard::pascal::frame::PowerVisit::Result OrchardGP106PowerVisit::observe(
    IOPCIDevice &pci,orchard::pascal::pmu::Status &out) {
    if (!enroll(pci)) return Visit::Result::refused;
    // Never wait on the provider's work loop. The monotonic deadline in
    // poll() covers registration too; cap iterations even for a stuck clock.
    unsigned sleeps=0;
    while (poll()==Poll::waiting) {
        if (sleeps>=250 || !offGate() || isInactive() || pci.isInactive() || !matches(&pci)) {
            cancel();
            break;
        }
        ++sleeps;
        IOSleep(1);
    }
    return finish(pci,out);
}

OrchardGP106PowerVisit::Poll OrchardGP106PowerVisit::poll() {
    if (!__atomic_load_n(&registered,__ATOMIC_ACQUIRE)) return Poll::refused;
    const auto state=__atomic_load_n(&phase,__ATOMIC_ACQUIRE);
    if (state!=waiting && state!=initial && state!=on && state!=confirmed) return Poll::refused;
    const auto paired=state==confirmed ? __atomic_load_n(&receipt,__ATOMIC_ACQUIRE) : 0;
    const auto now=visitTime();
    if (now<lastPoll || now-began>=250000000 ||
        (state==confirmed && (paired<began || now<paired))) {
        cancel();
        return Poll::refused;
    }
    lastPoll=now;
    return state==confirmed ? Poll::ready : Poll::waiting;
}

void OrchardGP106PowerVisit::unpin(IOPCIDevice &pci) {
    __atomic_store_n(&provider_,static_cast<IOPCIDevice *>(nullptr),__ATOMIC_RELEASE);
    pci.release();
    release();
}

bool OrchardGP106PowerVisit::advance(Phase before,Phase after) {
    unsigned expected=before;
    return __atomic_compare_exchange_n(&phase,&expected,unsigned(after),false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
}

OrchardGP106PowerVisit::Phase OrchardGP106PowerVisit::power(IOPMPowerFlags flags,unsigned long index) {
    if (index==kIOPCIDeviceOnState) {
        if (flags==kIOPMPowerOn) return on;
        if (flags==(kIOPMPowerOn|kIOPMInitialDeviceState)) return initial;
    }
    return cancelled;
}

bool OrchardGP106PowerVisit::matches(IOService *source) {
    return source && source==__atomic_load_n(&provider_,__ATOMIC_ACQUIRE) && getProvider()==source;
}

bool OrchardGP106PowerVisit::offGate() {
    auto *loop=getWorkLoop();
    return loop && !loop->onThread() && !loop->inGate();
}

void OrchardGP106PowerVisit::cancel() {
    __atomic_store_n(&phase,unsigned(cancelled),__ATOMIC_RELEASE);
    visit.invalidate();
}

bool OrchardGP106PowerVisit::enroll(IOPCIDevice &pci) {
    if (!advance(fresh,adding) || !offGate() || isInactive() || getProvider()!=&pci ||
        pci.isInactive() || pci.isOpen()) return false;
#ifdef KERNEL
    // Never select this path on a deployed board or radio profile.
    const UInt8 one=1;
    auto marker=OSDynamicCast(OSData,pci.getProperty("orchard,gp106-power-visit-trial"));
    if (!marker || !marker->isEqualTo(&one,1) || !matchesTrial(&pci,true)) return false;
#endif
    began=visitTime();
    if (!began) return false;
    lastPoll=began;
    retain();
    pci.retain();
    __atomic_store_n(&provider_,&pci,__ATOMIC_RELEASE);
    // Accept a paired notification racing registration, but never expose
    // it to the worker until registration itself has returned successfully.
    if (!advance(adding,waiting)) {
        unpin(pci);
        return false;
    }
    const auto flags=pci.registerInterestedDriver(this);
    if (flags!=kIOPMDeviceUsable) cancel();
    if (!flags) {
        unpin(pci);
        return false;
    }
    __atomic_store_n(&registered,true,__ATOMIC_RELEASE);
    return true;
}

orchard::pascal::frame::PowerVisit::Result OrchardGP106PowerVisit::finish(
    IOPCIDevice &pci,orchard::pascal::pmu::Status &out) {
    using Result=Visit::Result;
    if (!__atomic_load_n(&registered,__ATOMIC_ACQUIRE)) return Result::refused;
    if (!offGate() || __atomic_load_n(&provider_,__ATOMIC_ACQUIRE)!=&pci)
        return Result::cleanupUnconfirmed;
    const bool current=ready();
    if (!__atomic_exchange_n(&registered,false,__ATOMIC_ACQ_REL)) return Result::refused;
    orchard::pascal::pmu::Status sample{};
    auto result=current && matches(&pci) && advance(confirmed,working) ?
        visit.take(pci,*this,sample,began,lastPoll) : Result::refused;
    // A notification can arrive synchronously in either registration call.
    const auto before=visitTime();
    if (pci.deRegisterInterestedDriver(this)!=kIOReturnSuccess) {
        cancel();
        return Result::cleanupUnconfirmed;
    }
    if (result==Result::observed) {
        const auto after=visitTime();
        if (visit.releaseTime()<lastPoll || before<visit.releaseTime() ||
            after<before || after-began>=250000000 ||
            !matches(&pci) || isInactive() || pci.isInactive() || pci.isOpen() ||
            !advance(working,done)) result=Result::interrupted;
        else out=sample;
    }
    if (result!=Result::observed) cancel();
    if (result!=Result::cleanupUnconfirmed) unpin(pci);
    return result;
}

IOReturn OrchardGP106PowerVisit::powerStateWillChangeTo(IOPMPowerFlags flags,unsigned long index,IOService *source) {
    if (matches(source)) {
        if (advance(working,cancelled)) {
            const auto wait=visit.willChange();
            return wait ? static_cast<IOReturn>(wait) : kIOPMAckImplied;
        }
        const auto next=power(flags,index);
        if (next!=cancelled && advance(waiting,next)) return kIOPMAckImplied;
    }
    cancel();
    return kIOPMAckImplied;
}

IOReturn OrchardGP106PowerVisit::powerStateDidChangeTo(IOPMPowerFlags flags,unsigned long index,IOService *source) {
    const auto expected=power(flags,index);
    uint64_t empty=0;
    if (!matches(source) || expected==cancelled ||
        !__atomic_compare_exchange_n(&receipt,&empty,visitTime(),false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE) ||
        !advance(expected,confirmed)) cancel();
    return kIOPMAckImplied;
}

bool OrchardGP106PowerVisit::willTerminate(IOService *provider,IOOptionBits options) {
    cancel();
    return IOService::willTerminate(provider,options);
}

void OrchardGP106PowerVisit::stop(IOService *provider) {
    cancel();
    IOService::stop(provider);
}
