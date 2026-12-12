#include "MapperTrial.hpp"
#include "PCIState.hpp"
#include "TrainingMemory.hpp"
#include <IOKit/IOMapper.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSNumber.h>

class OrchardGP106MemoryTrial : public IOService {
    OSDeclareDefaultStructors(OrchardGP106MemoryTrial)
public:
    bool start(IOService *provider) override;
};
OSDefineMetaClassAndStructors(OrchardGP106MemoryTrial, IOService)

namespace {
struct Session {
    IOPCIDevice *pci;
    IOService *identity, *client;
    IOMapper *mapper = nullptr;
    IOReturn status = kIOReturnNotReady;
    bool identified() {
        auto state=OSDynamicCast(OSString,identity->getProperty("OrchardApertureState"));
        auto chip=OSDynamicCast(OSNumber,identity->getProperty("OrchardBoot0"));
        return state && state->isEqualTo("GP106-identified") && chip && orchard::gp106(chip->unsigned32BitValue()) &&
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
    const UInt8 yes=1;
    auto marker=pci ? OSDynamicCast(OSData,pci->getProperty("orchard,gp106-memory-trial")) : nullptr;
    if (!marker || !marker->isEqualTo(&yes,1) || !IOService::start(provider)) return false;
    Session session{pci,provider,this};
    setProperty("OrchardTrainingMemoryState",orchard::qualifyMemory(session));
    setProperty("OrchardTrainingMemoryStatus",static_cast<UInt32>(session.status),32);
    registerService();
    return true;
}
