// SPDX-License-Identifier: MIT
#include "PowerVisit.hpp"
#include "PCIState.hpp"
#include <IOKit/IOMapper.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <kern/clock.h>

namespace orchard::pascal::frame {
namespace {
uint64_t nanoseconds() {
    uint64_t ticks=0,ns=0;
    clock_get_uptime(&ticks);
    absolutetime_to_nanoseconds(ticks,&ns);
    return ns;
}
}

bool VisitBudget::operator()() {
    const auto tick=nanoseconds();
    if (!start || tick<previous) return audit.fail("clock-reversed");
    previous=tick;
    return tick-start<250000000 || audit.fail("deadline");
}

unsigned PowerVisit::willChange() {
    const auto delay=drain.will(nanoseconds());
    __atomic_add_fetch(&epoch,1,__ATOMIC_ACQ_REL);
    return delay;
}

void PowerVisit::invalidate() {
    drain.retire();
    __atomic_add_fetch(&epoch,1,__ATOMIC_ACQ_REL);
}

PowerVisit::Result PowerVisit::take(IOPCIDevice &pci,IOService &owner,pmu::Status &out,
                                    uint64_t began,uint64_t receipt) {
    if (__atomic_exchange_n(&claimed,true,__ATOMIC_ACQ_REL) || !drain.enter()) return Result::refused;
    BoardWindow probe;
    if (!began) began=receipt=nanoseconds();
    VisitBudget timeLeft{probe.audit,began,receipt};
    const auto system=[] { return reinterpret_cast<uintptr_t>(
        __atomic_load_n(&IOMapper::gSystem,__ATOMIC_ACQUIRE)); };
    const MapperBinding binding{system()};
    const auto current=[&] { return __atomic_load_n(&epoch,__ATOMIC_ACQUIRE)==1; };
    const auto present=[&] {
        return !pci.isInactive() && !owner.isInactive() && owner.getProvider()==&pci;
    };
    bool opened=false,changed=false,restored=false,closed=false,observed=false;
    auto owned=[&] { return present() && (opened ? pci.isOpen(&owner) : !pci.isOpen()); };
    const auto live=[&] {
        return current() && drain.running() && owned() && binding.ready(system()) && timeLeft() &&
               drain.running() && current();
    };
    OSObject *pin=nullptr;
    pmu::Status sample{};
    Config idle{};
    uint32_t base=0;
    auto sameBar=[&] {
        return base && live() && pci.configRead32(kIOPCIConfigBaseAddress0)==base && live();
    };
    auto inspect=[&] {
        if (!live()) return;
        pin=pci.copyProperty("iommu-parent");
        auto mapper=OSDynamicCast(IOMapper,pin);
        if (!mapper || reinterpret_cast<uintptr_t>(mapper)==binding.system ||
            mapper->isInactive() || !mapper->metaCast("AppleVTDDeviceMapper") ||
            mapper->getPageSize()!=4096 || !live()) return;
        auto bound=[&] {
            if (!live() || mapper->isInactive()) return false;
            auto parent=pci.copyProperty("iommu-parent");
            const bool sameMapper=binding.bound(system(),reinterpret_cast<uintptr_t>(mapper),
                                                reinterpret_cast<uintptr_t>(OSDynamicCast(IOMapper,parent)));
            OSSafeReleaseNULL(parent);
            return sameMapper && live();
        };
        idle=quietConfig(pci,live);
        if (!dmaIdle(idle) || !bound() || !pci.open(&owner)) return;
        opened=true;
        if (!bound() || !same(quietConfig(pci,live),idle) || !live()) return;
        base=pci.configRead32(kIOPCIConfigBaseAddress0);
        if (!base || (base&0xffffffu) || !live()) return;
        auto bar=pci.getDeviceMemoryWithRegister(kIOPCIConfigBaseAddress0);
        IOByteCount length=0;
        if (!bar || !live() || bar->getLength()!=0x1000000 ||
            bar->getPhysicalSegment(0,&length,kIOMemoryMapperNone)!=base || length!=0x1000000 ||
            !bound() || !same(quietConfig(pci,live),idle) || !sameBar()) return;

        // setMemoryEnable returns the previous bit. Never undo a bit
        // acquired elsewhere. No other PCI command bit belongs to us.
        if (pci.setMemoryEnable(true)) return;
        changed=true;
        const Lease lease{1,0,base,uint16_t(idle.command|2)};
        if (!bound() || !sameBar()) return;
        observed=probe.take({pci,owner,*mapper,binding,epoch,bar,drain,timeLeft},lease,sample) &&
                 orchard_power_reason(sample.word) && bound();
    };
    inspect();
    if (changed) {
        // Only an owned restore may continue after a power notification.
        // A retired, expired or removed provider gets no config access.
        auto undo=[&] { return drain.restoring(nanoseconds) && owned() && drain.restoring(nanoseconds); };
        const auto state=quietConfig(pci,undo);
        if (same(state,{true,uint16_t(idle.command|2),0}) && undo()) {
            const bool previouslyEnabled=pci.setMemoryEnable(false);
            restored=same(quietConfig(pci,undo),idle) && previouslyEnabled;
            // Closing the provider can restore its original BAR. Reject
            // a moved aperture even if it looks normal again after close.
            if (observed && restored && !sameBar()) observed=false;
        }
    }
    if (opened && pci.isOpen(&owner)) {
        pci.close(&owner);
        opened=false;
        closed=!pci.isOpen();
    }
    OSSafeReleaseNULL(pin);
    const bool released=observed && restored && closed && same(quietConfig(pci,live),idle) && sameBar();
    const auto exit=drain.leaveChecked(nanoseconds,[&] { return !opened && present() && !pci.isOpen(); },
                                      [&] { return pci.acknowledgePowerChange(&owner)==kIOReturnSuccess; });
    if (opened || (changed && (!closed || !restored || !probe.audit.drops)) ||
        exit==PowerDrain::Exit::ackFailed || exit==PowerDrain::Exit::expired) return Result::cleanupUnconfirmed;
    if (exit!=PowerDrain::Exit::complete || !current()) return Result::interrupted;
    if (!released) return Result::refused;
    releasedAt=timeLeft.previous;
    out=sample;
    return Result::observed;
}
}
