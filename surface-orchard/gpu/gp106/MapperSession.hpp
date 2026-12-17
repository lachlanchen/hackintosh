#pragma once
#include "PCIState.hpp"
#include "TrainingMemory.hpp"
#include <IOKit/IOMapper.h>
#include <libkern/c++/OSData.h>
#include <libkern/version.h>

namespace {
inline __attribute__((always_inline)) bool matchesTrial(IOPCIDevice *pci, bool deferred) {
    if (!pci || pci->isInactive() || version_major!=24 || version_minor!=6 || version_revision!=0)
        return false;
    auto root=IORegistryEntry::getRegistryRoot();
    OSObject *value=root ? root->copyProperty("OS Build Version") : nullptr;
    auto version=OSDynamicCast(OSString,value);
    const bool ok=version && version->isEqualTo("24G720");
    OSSafeReleaseNULL(value);
    if (!ok) return false;
    const UInt8 one=1;
    auto marked=[&](const char *key) {
        auto marker=OSDynamicCast(OSData,pci->getProperty(key));
        return marker && marker->isEqualTo(&one,1);
    };
    if (!deferred) return marked("orchard,gp106-aperture-trial") && marked("orchard,gp106-memory-trial");
#ifdef ORCHARD_BOARD_WINDOW
    if (!marked("orchard,gp106-board-trial")) return false;
#ifdef ORCHARD_ENGINE_PATHS
    if (!marked("orchard,gp106-path-trial")) return false;
#ifdef ORCHARD_POWER_DRAIN
    if (!marked("orchard,gp106-drain-trial")) return false;
#ifdef ORCHARD_DOMAIN_LEASE
    if (!marked("orchard,gp106-lease-trial")) return false;
#ifdef ORCHARD_HOST_SURVEY
    if (!marked("orchard,gp106-host-trial")) return false;
#ifdef ORCHARD_BOARD_AUDIT
    if (!marked("orchard,gp106-sizing-trial") || !marked("orchard,gp106-pmu-trial") ||
        !marked("orchard,gp106-audit-trial")) return false;
#endif
#endif
#endif
#endif
#endif
#endif
    return marked("orchard,gp106-manual-trial") && marked("orchard,gp106-memory-trial") &&
        !pci->getProperty("orchard,gp106-aperture-trial") && !pci->getProperty("orchard,gp106-id-trial");
}

// Each trial verifies its own provider chain before opening the same mapping path.
struct Session {
    IOPCIDevice *pci;
    IOService *identity, *client;
    IOMapper *mapper = nullptr;
    IOReturn status = kIOReturnNotReady;
#ifdef ORCHARD_DOMAIN_LEASE
    const char *selection="not-requested";
#endif
    bool identified();
    orchard::Config sample() { return orchard::pciState(pci); }
    bool open() { return !pci->isOpen() && pci->open(client); }
    bool selectMapper() {
        // Intel's device mapper can be a direct IOMapper on the endpoint.
        // Do not wait at boot on an unresolved phandle or fall back to gSystem.
        OSObject *obj=pci->copyProperty("iommu-parent");
        auto m=OSDynamicCast(IOMapper,obj);
#ifdef ORCHARD_DOMAIN_LEASE
        if (!obj) selection="absent";
        else if (!m) selection="unresolved";
        else if (m==__atomic_load_n(&IOMapper::gSystem,__ATOMIC_ACQUIRE)) selection="shared";
        else if (!m->metaCast("AppleVTDDeviceMapper")) selection="wrong-class";
        else if (m->isInactive()) selection="inactive";
        else if (m->getPageSize()!=4096) selection="wrong-page";
        else {
            selection=m->getRegistryEntryID() ? "registered" : "private";
            mapper=m;
            return true;
        }
#else
        if (m && m!=IOMapper::gSystem && m->metaCast("AppleVTDDeviceMapper") &&
            !m->isInactive() && m->getPageSize()==4096) {
            mapper=m;
            return true;
        }
#endif
        if (obj) obj->release();
        return false;
    }
    const char *exercise() {
        orchard::pascal::TrainingMemory memory;
        IOReturn cleanup=kIOReturnSuccess;
        status=memory.prepare(*mapper,1,cleanup);
        if (cleanup!=kIOReturnSuccess) { status=cleanup; return "unmap-not-confirmed"; }
        if (status!=kIOReturnSuccess) return "training-map-failed";
        status=memory.checkInitialImage();
        IOReturn unmap=memory.discard();
        if (unmap!=kIOReturnSuccess) { status=unmap; return "unmap-not-confirmed"; }
        return status==kIOReturnSuccess ? "training-memory-prepared-and-released" : "initial-image-check-failed";
    }
    void close() {
        if (mapper) mapper->release();
        pci->close(client);
    }
};
}
