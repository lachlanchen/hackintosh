// SPDX-License-Identifier: MIT
#include "PowerVisitService.hpp"
#ifdef KERNEL
#include "MapperSession.hpp"
#include <IOKit/IOWorkLoop.h>
OSDefineMetaClassAndStructors(OrchardGP106PowerVisit,IOService)
#endif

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
    __atomic_store_n(&provider_,&pci,__ATOMIC_RELEASE);
    // XNU queues insertion; its return value alone cannot authorize a read.
    const auto flags=pci.registerInterestedDriver(this);
    registered=flags!=0;
    if (flags!=kIOPMDeviceUsable || !advance(adding,waiting)) cancel();
    return registered;
}

orchard::pascal::frame::PowerVisit::Result OrchardGP106PowerVisit::finish(
    IOPCIDevice &pci,orchard::pascal::pmu::Status &out) {
    using Result=Visit::Result;
    if (!registered) return Result::refused;
    if (!offGate() || __atomic_load_n(&provider_,__ATOMIC_ACQUIRE)!=&pci)
        return Result::cleanupUnconfirmed;
    registered=false;
    orchard::pascal::pmu::Status sample{};
    const auto result=matches(&pci) && advance(confirmed,working) ?
        visit.take(pci,*this,sample) : Result::refused;
    // A notification can arrive synchronously in either registration call.
    if (pci.deRegisterInterestedDriver(this)!=kIOReturnSuccess) {
        cancel();
        return Result::cleanupUnconfirmed;
    }
    if (result!=Result::observed) {
        cancel();
        return result;
    }
    if (!matches(&pci) || isInactive() || pci.isInactive() || pci.isOpen() ||
        !advance(working,done)) return Result::interrupted;
    out=sample;
    return Result::observed;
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
    if (!matches(source) || expected==cancelled || !advance(expected,confirmed)) cancel();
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
