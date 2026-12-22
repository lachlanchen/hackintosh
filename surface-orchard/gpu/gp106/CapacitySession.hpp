// SPDX-License-Identifier: MIT
#pragma once
#ifndef ORCHARD_CAPACITY_ONLY
#error "Not part of the two-step qualification build"
#endif
#include "CapacityTrial.hpp"

namespace {
// Bound to the same open PCI provider as the training-memory owner.
// The selected probe owns and releases all CPU mappings.
struct CapacitySession : Session {
    using Receipt=orchard::pascal::frame::Receipt;
    orchard::MapperBinding binding;
    const uint64_t &generation;

    orchard::Config pciState(uint64_t endpoint) const {
        if (client->isInactive() || client->getProvider()!=pci || pci->isInactive() ||
            pci->getRegistryEntryID()!=endpoint)
            return {false,0xffff,-1};
        return orchard::pciState(pci);
    }
    bool bound(Receipt r) const {
#ifdef ORCHARD_DOMAIN_LEASE
        if (!mapper || !r.domain || !r.domain->same(*mapper)) return false;
#endif
        return mapper && mapper->getRegistryEntryID()==r.mapper && !mapper->isInactive() &&
               mapper->getPageSize()==4096 && pci->isOpen(client) && current(r,true);
    }
    bool pin(Receipt r,uint32_t &base) {
        if (!selectMapper() || !bound(r)) return false;
        auto bar=pci->getDeviceMemoryWithRegister(kIOPCIConfigBaseAddress0);
        base=pci->configRead32(kIOPCIConfigBaseAddress0);
        IOByteCount length=0;
        return bar && bar->getLength()==0x1000000 &&
               bar->getPhysicalSegment(0,&length,kIOMemoryMapperNone)==base && length==0x1000000;
    }
#ifdef ORCHARD_WORD_REVIEW
    const orchard::PowerDrain *wordWindow=nullptr;
    orchard::WordChange changeDecode(Receipt receipt,bool enable) {
        const auto currentOwner=[&] {
            return wordWindow && !client->isInactive() && client->getProvider()==pci &&
                   !pci->isInactive() && pci->isOpen(client) &&
                   pci->getRegistryEntryID()==receipt.endpoint && orchard::commandWindow(*wordWindow,enable);
        };
        auto expected=receipt.initial;
        if (!enable) expected.command|=2;
        if (!currentOwner() || (enable && !bound(receipt)) ||
            !orchard::same(expected,pciState(receipt.endpoint))) return orchard::WordChange::denied;
        return orchard::decodeWord(*pci,receipt.initial.command,enable,currentOwner);
    }
#else
    bool memoryEnable(bool enable) { return pci->setMemoryEnable(enable); }
#endif
#ifdef ORCHARD_INVENTORY_ONLY
#ifdef ORCHARD_BOARD_WINDOW
#ifndef ORCHARD_PMU_STATUS
    orchard::pascal::frame::BoardScratch *scratch=nullptr;
#endif
#ifdef ORCHARD_BOARD_AUDIT
    orchard::pascal::frame::BoardAudit audit{};
#endif
#ifdef ORCHARD_PMU_STATUS
    bool readPower(orchard::pascal::frame::Lease lease,orchard::pascal::pmu::Status &out) {
        orchard::pascal::frame::BoardWindow probe;
        const bool ok=probe.take({*pci,*client,*mapper,binding,generation},lease,out);
        audit=probe.audit;
        return ok;
    }
#else
    bool readBoard(orchard::pascal::frame::Lease lease,orchard::pascal::frame::BoardEvidence &out) {
        orchard::pascal::frame::BoardWindow probe;
#ifdef ORCHARD_BOARD_CAPTURE
        probe.capture=true;
#endif
#ifdef ORCHARD_BOARD_AUDIT
        const bool ok=scratch && probe.take({*pci,*client,*mapper,binding,generation},lease,*scratch,out);
        audit=probe.audit;
        return ok;
#else
        return scratch && probe.take({*pci,*client,*mapper,binding,generation},lease,*scratch,out);
#endif
    }
#endif
#endif
    bool read(orchard::pascal::frame::Lease lease,orchard::pascal::frame::Survey &out) {
        orchard::pascal::frame::InventoryProbe probe;
        return probe.take({*pci,*client,*mapper,binding,generation},lease,out);
    }
#else
    bool read(orchard::pascal::frame::Lease lease,orchard::pascal::frame::Reading &out) {
        orchard::pascal::frame::Probe probe;
        return orchard::pascal::frame::measure(probe,{*pci,*client,*mapper,binding,generation},
                                               lease,out);
    }
#endif
    void close() {
        Session::close();
        mapper=nullptr;
    }
    bool released(Receipt r) const { return !mapper && !pci->isOpen() && current(r,false); }
private:
    bool current(Receipt r,bool opened) const {
        if (__atomic_load_n(&generation,__ATOMIC_ACQUIRE)!=r.generation ||
            client->isInactive() || client->getProvider()!=pci || !matchesTrial(pci,true) ||
            pci->getRegistryEntryID()!=r.endpoint) return false;
        OSObject *value=pci->copyProperty("iommu-parent");
        auto parent=OSDynamicCast(IOMapper,value);
        const auto address=reinterpret_cast<uintptr_t>(parent);
        const bool ok=parent && (!opened || parent==mapper) &&
#ifdef ORCHARD_DOMAIN_LEASE
                      r.domain && r.domain->same(*parent) &&
#endif
                      parent->getRegistryEntryID()==r.mapper && !parent->isInactive() &&
                      parent->metaCast("AppleVTDDeviceMapper") && parent->getPageSize()==4096 &&
                      binding.bound(systemMapper(),address,address);
        OSSafeReleaseNULL(value);
        return ok && __atomic_load_n(&generation,__ATOMIC_ACQUIRE)==r.generation;
    }
};
}
