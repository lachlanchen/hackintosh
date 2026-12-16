// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "TrialPeers.hpp"
#include <IOKit/IOMapper.h>

namespace orchard::fusion {
// Retain identities, not an open on the radio. Never read or write its BARs.
class StationVideo {
    IOService *card=nullptr;
    IOPCIDevice *pci=nullptr;
    IOMapper *domain=nullptr;
    bool attempted=false;

public:
    StationVideo()=default;
    StationVideo(const StationVideo &)=delete;
    StationVideo &operator=(const StationVideo &)=delete;
    void drop() {
        OSSafeReleaseNULL(domain);
        OSSafeReleaseNULL(pci);
        OSSafeReleaseNULL(card);
    }
    bool current() const {
        if (!card || !pci || !domain || card->isInactive() || pci->isInactive() ||
            domain->isInactive() || card->getProvider()!=pci ||
            domain==__atomic_load_n(&IOMapper::gSystem,__ATOMIC_ACQUIRE) ||
            card->getProperty("OrchardNativePort")!=kOSBooleanTrue ||
            card->getProperty("OrchardStationStopped") || card->getProperty("OrchardNoticeError"))
            return false;
        OSObject *parent=pci->copyProperty("iommu-parent");
        const bool valid=parent==domain;
        OSSafeReleaseNULL(parent);
        return valid && !domain->isInactive() && !card->isInactive() && !pci->isInactive() &&
            card->getProvider()==pci;
    }
    bool separate(IOMapper &receiver) const {
        return domain && domain!=&receiver && domain->getRegistryEntryID()!=receiver.getRegistryEntryID()
               && current();
    }
    bool acquire() {
        if (attempted) return false;
        attempted=true;
        OSDictionary *match=IOService::serviceMatching("MarvellW8897Controller");
        OSIterator *it=match ? IOService::getMatchingServices(match) : nullptr;
        OSSafeReleaseNULL(match);
        if (!it) return false;
        card=OSDynamicCast(IOService,it->getNextObject());
        if (card) card->retain();
        IORegistryEntry *parent=card ? card->copyParentEntry(gIOServicePlane) : nullptr;
        pci=OSDynamicCast(IOPCIDevice,parent);
        if (!pci) OSSafeReleaseNULL(parent);
        OSObject *mapper=pci ? pci->copyProperty("iommu-parent") : nullptr;
        domain=OSDynamicCast(IOMapper,mapper);
        if (!domain) OSSafeReleaseNULL(mapper);
        const bool ok=domain && !it->getNextObject() && it->isValid() && current() &&
            pci->getBusNumber()==1 && !pci->getDeviceNumber() && !pci->getFunctionNumber() &&
            mark(*pci,"orchard,fusion") && mark(*pci,"orchard,station-mapped") &&
            mark(*pci,"orchard,native-wifi-ready") && pci->isOpen(card) &&
            card->getProperty("IOPCIUseDeviceMapper")==kOSBooleanTrue &&
            card->getProperty("OrchardNativeController")==kOSBooleanTrue &&
            same(*card,"OrchardStationMapper","device-v1") &&
            domain->metaCast("AppleVTDDeviceMapper") && domain->getPageSize()==4096 &&
            domain->getRegistryEntryID() && it->isValid() && current();
        it->release();
        if (!ok) drop();
        return ok;
    }
};
}
