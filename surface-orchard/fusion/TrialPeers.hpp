// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <IOKit/pci/IOPCIDevice.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSString.h>
#ifdef ORCHARD_DOMAIN_LEASE
#include "DomainLease.hpp"
#include "EngineReport.h"
#endif
#ifdef ORCHARD_PMU_WINDOW
#if !defined(ORCHARD_DOMAIN_LEASE) || !defined(ORCHARD_BOOT_LIMITS) || !defined(ORCHARD_HOST_SURVEY)
#error "Board PMU companions require the full retained survey"
#endif
#include "PmuReport.h"
#endif

namespace orchard::fusion {
inline bool same(IORegistryEntry &entry,const char *key,const char *expected) {
    OSObject *value=entry.copyProperty(key);
    auto string=OSDynamicCast(OSString,value);
    const bool equal=string && string->isEqualTo(expected);
    OSSafeReleaseNULL(value);
    return equal;
}

inline bool number(IORegistryEntry &entry,const char *key,uint64_t expected) {
    OSObject *value=entry.copyProperty(key);
    auto n=OSDynamicCast(OSNumber,value);
    const bool equal=n && n->unsigned64BitValue()==expected;
    OSSafeReleaseNULL(value);
    return equal;
}

inline bool mark(IORegistryEntry &entry,const char *key) {
    OSObject *value=entry.copyProperty(key);
    auto d=OSDynamicCast(OSData,value);
    const UInt8 one=1;
    const bool ok=d && d->isEqualTo(&one,1);
    OSSafeReleaseNULL(value);
    return ok;
}

// Only consult a unique live sibling on a manual request. Never wait for
// another driver's matching or open another driver's PCI device.
template<class Inspect>
bool released(const char *kind,const char *tag,Inspect inspect
#ifdef ORCHARD_PMU_WINDOW
              ,bool (*parentCheck)(IOPCIDevice &)=nullptr
#endif
              ) {
    OSDictionary *match=IOService::serviceMatching(kind);
    OSIterator *it=match ? IOService::getMatchingServices(match) : nullptr;
    OSSafeReleaseNULL(match);
    if (!it) return false;
    auto owner=OSDynamicCast(IOService,it->getNextObject());
    IORegistryEntry *parent=owner ? owner->copyParentEntry(gIOServicePlane) : nullptr;
    auto pci=OSDynamicCast(IOPCIDevice,parent);
    const bool ok=pci && !it->getNextObject() && it->isValid() && !pci->isInactive() &&
        !owner->isInactive() && mark(*pci,tag) && !pci->isOpen() &&
#ifdef ORCHARD_PMU_WINDOW
        (!parentCheck || parentCheck(*pci)) &&
#endif
        inspect(*owner) &&
        owner->getProvider()==pci && !owner->isInactive() && !pci->isInactive() &&
        !pci->isOpen() && it->isValid();
    OSSafeReleaseNULL(parent);
    it->release();
    return ok;
}

inline bool gpuReleased() {
    return released("OrchardGP106Qualification","orchard,gp106-manual-trial",[](IOService &g) {
        return same(g,"OrchardAperturePolicy","inventory-v1") &&
            same(g,"OrchardApertureState","GP106-identified") &&
            same(g,"OrchardBAR0Check","physical-confirmed") &&
            number(g,"OrchardBoot0",0x136000a1) &&
            g.getProperty("OrchardDecodeRestored")==kOSBooleanTrue &&
            same(g,"OrchardTrainingMemoryState","training-memory-prepared-and-released") &&
            number(g,"OrchardTrainingMemoryStatus",0) &&
            (same(g,"OrchardCapacityState","size-confirmed-and-released") ||
             same(g,"OrchardCapacityState","init-needed-and-released") ||
             same(g,"OrchardCapacityState","unknown-table-and-released"));
    });
}
}
