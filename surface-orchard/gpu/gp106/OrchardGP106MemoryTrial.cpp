#include "MapperTrial.hpp"
#include "PCIState.hpp"
#include "TrainingMemory.hpp"
#include <IOKit/IOMapper.h>
#include <IOKit/IOUserClient.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/version.h>
#include <sys/kauth.h>

class OrchardGP106MemoryTrial : public IOService {
    OSDeclareDefaultStructors(OrchardGP106MemoryTrial)
    orchard::MemoryRequest request;
public:
    bool start(IOService *provider) override;
    IOReturn setProperties(OSObject *value) override;
};
OSDefineMetaClassAndStructors(OrchardGP106MemoryTrial, IOService)

namespace {
bool supported(IOPCIDevice *pci) {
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
    return marked("orchard,gp106-aperture-trial") && marked("orchard,gp106-memory-trial");
}

struct Session {
    IOPCIDevice *pci;
    IOService *identity, *client;
    IOMapper *mapper = nullptr;
    IOReturn status = kIOReturnNotReady;
    bool identified() {
        auto state=OSDynamicCast(OSString,identity->getProperty("OrchardApertureState"));
        auto chip=OSDynamicCast(OSNumber,identity->getProperty("OrchardBoot0"));
        return !client->isInactive() && !identity->isInactive() && !pci->isInactive() &&
               client->getProvider()==identity && identity->getProvider()==pci &&
               state && state->isEqualTo("GP106-identified") && chip && chip->unsigned64BitValue()==0x136000a1 &&
               identity->getProperty("OrchardDecodeEnableIssued")==kOSBooleanTrue &&
               identity->getProperty("OrchardDecodeRestored")==kOSBooleanTrue;
    }
    orchard::Config sample() { return orchard::pciState(pci); }
    bool open() { return !pci->isOpen() && pci->open(client); }
    bool selectMapper() {
        // Intel's device mapper can be a direct IOMapper on the endpoint.
        // Do not wait at boot on an unresolved phandle or fall back to gSystem.
        auto obj=pci->copyProperty("iommu-parent");
        auto m=OSDynamicCast(IOMapper,obj);
        if (m && m!=IOMapper::gSystem && m->metaCast("AppleVTDDeviceMapper") &&
            !m->isInactive() && m->getPageSize()==4096) {
            mapper=m;
            return true;
        }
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

bool OrchardGP106MemoryTrial::start(IOService *provider) {
    auto pci=OSDynamicCast(IOPCIDevice,provider->getProvider());
    // Merely attaching must not open PCI, inspect registers or allocate DMA memory.
    if (!supported(pci) || !IOService::start(provider) ||
        !setProperty("OrchardTrainingMemoryState","waiting-for-local-request")) return false;
    registerService();
    return true;
}

IOReturn OrchardGP106MemoryTrial::setProperties(OSObject *value) {
    if (kauth_getuid()!=0 ||
        IOUserClient::clientHasPrivilege(current_task(),kIOClientPrivilegeAdministrator)!=kIOReturnSuccess)
        return kIOReturnNotPrivileged;
    auto dict=OSDynamicCast(OSDictionary,value);
    if (!dict || dict->getCount()!=1 || dict->getObject("QualifyTrainingMemory")!=kOSBooleanTrue)
        return kIOReturnBadArgument;
    if (isInactive() || !IOMapper::gSystem) return kIOReturnNotReady;
    IORegistryEntry *parent=copyParentEntry(gIOServicePlane);
    auto provider=OSDynamicCast(IOService,parent);
    IORegistryEntry *grandparent=provider ? provider->copyParentEntry(gIOServicePlane) : nullptr;
    auto pci=OSDynamicCast(IOPCIDevice,grandparent);
    IOReturn rc=kIOReturnNotReady;
    Session session{pci,provider,this};
    if (supported(pci) && session.identified()) {
        if (!request.claim()) rc=kIOReturnExclusiveAccess;
        else if (!setProperty("OrchardTrainingMemoryState","checking")) rc=kIOReturnNoMemory;
        else {
            const char *state=orchard::qualifyMemory(session);
            if (!setProperty("OrchardTrainingMemoryStatus",static_cast<UInt32>(session.status),32) ||
                !setProperty("OrchardTrainingMemoryState",state)) rc=kIOReturnNoMemory;
            else rc=!strcmp(state,"training-memory-prepared-and-released") ?
                kIOReturnSuccess : kIOReturnIOError;
        }
    }
    OSSafeReleaseNULL(grandparent);
    OSSafeReleaseNULL(parent);
    return rc;
}
