#include "MapperTrial.hpp"
#include "MapperSession.hpp"
#include <IOKit/IOUserClient.h>
#include <libkern/c++/OSNumber.h>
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
    return matchesTrial(pci,false);
}

inline bool Session::identified() {
    auto state=OSDynamicCast(OSString,identity->getProperty("OrchardApertureState"));
    auto chip=OSDynamicCast(OSNumber,identity->getProperty("OrchardBoot0"));
    return !client->isInactive() && !identity->isInactive() && !pci->isInactive() &&
           client->getProvider()==identity && identity->getProvider()==pci &&
           state && state->isEqualTo("GP106-identified") && chip && chip->unsigned64BitValue()==0x136000a1 &&
           identity->getProperty("OrchardDecodeEnableIssued")==kOSBooleanTrue &&
           identity->getProperty("OrchardDecodeRestored")==kOSBooleanTrue;
}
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
