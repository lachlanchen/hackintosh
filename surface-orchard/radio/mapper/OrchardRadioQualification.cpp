// SPDX-License-Identifier: MIT
#include "RadioMapper.hpp"
#include <IOKit/IOUserClient.h>
#include <IOKit/pci/IOPCIDevice.h>
#include <libkern/c++/OSData.h>
#include <libkern/version.h>
#include <sys/kauth.h>

class OrchardRadioQualification final : public IOService {
    OSDeclareDefaultStructors(OrchardRadioQualification)
    orchard::radio::OneShot gate;
    uint64_t generation=1;

    // No wake / detach recovery in a one-shot experiment. Invalidate
    // without waiting for memory allocation or the PCI open lock.
    void invalidate() { __atomic_store_n(&generation,0,__ATOMIC_RELEASE); }
    bool current() const { return __atomic_load_n(&generation,__ATOMIC_ACQUIRE)==1; }
public:
    bool start(IOService *) override;
    IOReturn setProperties(OSObject *) override;
    IOReturn powerStateWillChangeTo(IOPMPowerFlags,unsigned long,IOService *) override {
        invalidate();
        return kIOPMAckImplied;
    }
    IOReturn powerStateDidChangeTo(IOPMPowerFlags,unsigned long,IOService *) override {
        invalidate();
        return kIOPMAckImplied;
    }
    bool willTerminate(IOService *provider,IOOptionBits options) override {
        invalidate();
        return IOService::willTerminate(provider,options);
    }
    void stop(IOService *provider) override {
        invalidate();
        provider->deRegisterInterestedDriver(this);
        IOService::stop(provider);
    }
};
OSDefineMetaClassAndStructors(OrchardRadioQualification, IOService)

namespace {
bool recorded(IOPCIDevice *pci) {
    if (!pci || pci->isInactive() || version_major!=24 || version_minor!=6 ||
        version_revision!=0) return false;
    auto root=IORegistryEntry::getRegistryRoot();
    OSObject *value=root ? root->copyProperty("OS Build Version") : nullptr;
    auto version=OSDynamicCast(OSString,value);
    const bool ok=version && version->isEqualTo("24G720");
    OSSafeReleaseNULL(value);
    auto data=[&](const char *key,UInt32 expected,unsigned bytes=4) {
        auto obj=pci->copyProperty(key);
        auto field=OSDynamicCast(OSData,obj);
        const bool match=field && field->isEqualTo(&expected,bytes);
        OSSafeReleaseNULL(obj);
        return match;
    };
    return ok && data("orchard,8897-map-trial",1,1) && data("iommu-selection",0) &&
        data("vendor-id",0x11ab) && data("device-id",0x2b38) &&
        data("subsystem-vendor-id",7) && data("subsystem-id",0x045e) &&
        data("class-code",0x020000) && data("revision-id",0) &&
        !pci->getProperty("IOPCIUseDeviceMapper") && !pci->getProperty("iommu-parent");
}

const char *descriptionOf(orchard::radio::Result r) {
    using orchard::radio::Result;
    switch (r) {
        case Result::refused: return "configuration-or-domain-refused";
        case Result::allocation: return "host-buffer-failed";
        case Result::preparation: return "prepare-failed";
        case Result::address: return "address-not-proven";
        case Result::synchronization: return "synchronization-failed";
        case Result::changed: return "owner-changed";
        case Result::release: return "release-not-confirmed";
        case Result::busy: return "already-open";
        case Result::open: return "open-refused";
        case Result::close: return "close-not-confirmed";
        case Result::mapper: return "preexisting-domain";
        case Result::passed: return "host-span-checked-and-released";
    }
    return "unknown-result";
}
}

bool OrchardRadioQualification::start(IOService *provider) {
    // Registry only. Never open, read configuration space or allocate
    // mappings in start(), even on the explicit test profile.
    if (!recorded(OSDynamicCast(IOPCIDevice,provider)) || !IOService::start(provider) ||
        getProperty("IOPCIUseDeviceMapper")!=kOSBooleanTrue ||
        !setProperty("OrchardRadioMapPolicy","host-only-v1") ||
        !setProperty("OrchardRadioMapState","waiting-for-local-request") ||
        !provider->registerInterestedDriver(this)) return false;
    registerService();
    return true;
}

IOReturn OrchardRadioQualification::setProperties(OSObject *value) {
    if (kauth_getuid()!=0 ||
        IOUserClient::clientHasPrivilege(current_task(),kIOClientPrivilegeAdministrator)!=kIOReturnSuccess)
        return kIOReturnNotPrivileged;
    const auto dict=OSDynamicCast(OSDictionary,value);
    if (!dict || dict->getCount()!=1 || dict->getObject("Check8897HostMapping")!=kOSBooleanTrue)
        return kIOReturnBadArgument;
    if (!gate.take()) return kIOReturnExclusiveAccess;
    if (!setProperty("OrchardRadioMapState","checking")) return kIOReturnNoMemory;
    auto parent=copyParentEntry(gIOServicePlane);
    auto pci=OSDynamicCast(IOPCIDevice,parent);
    using orchard::radio::Result;
    Result result=Result::refused;
    if (current() && !isInactive() && getProvider()==pci && recorded(pci)) {
        result=orchard::radio::qualifyClosed(*pci,*this,generation);
        if (result==Result::passed &&
            (!current() || isInactive() || getProvider()!=pci || pci->isInactive() || pci->isOpen()))
            result=Result::changed;
    }
    OSSafeReleaseNULL(parent);
    if (!setProperty("OrchardRadioMapState",descriptionOf(result))) return kIOReturnNoMemory;
    return result==Result::passed && current() ? kIOReturnSuccess : kIOReturnIOError;
}
