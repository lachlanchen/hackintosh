// SPDX-License-Identifier: GPL-2.0-only
// Included inside the plain IOService, before the Wi-Fi family matches.
orchard::fusion::RadioPhase trial;

static uint64_t parentID(IOPCIDevice &pci) {
    OSObject *property=pci.copyProperty("iommu-parent");
    if (!property) return 0;
    auto mapper=OSDynamicCast(IOMapper,property);
    uint64_t result=UINT64_MAX;
    if (mapper && !mapper->isInactive() && mapper->metaCast("AppleVTDDeviceMapper") &&
        mapper->getPageSize()==4096 && mapper->getRegistryEntryID())
        result=mapper->getRegistryEntryID();
    property->release();
    return result;
}

bool companions() {
    using namespace orchard::fusion;
    return trial.live() && gpuReleased() &&
        released("OrchardFrontVideo","orchard,cio2-mapped",[](IOService &c) {
            return c.getProperty("IOPCIUseDeviceMapper")==kOSBooleanTrue &&
                same(c,"OrchardCameraMapState","sealed") && !c.isOpen();
        }) && trial.live();
}

IOReturn checkMap(IOPCIDevice &pci) {
    if (!trial.begin()) return kIOReturnExclusiveAccess;
    if (!setProperty("OrchardRadioMapState","checking")) return kIOReturnNoMemory;
    const auto id=pci.getRegistryEntryID();
    if (orchard::radio::qualifyClosed(pci,*this,trial.epoch)!=orchard::radio::Result::passed ||
        !companions() || pci.isOpen() || id!=pci.getRegistryEntryID() ||
        !setProperty("OrchardRadioMapState","host-span-checked-and-released") ||
        !trial.finish(id,parentID(pci))) {
        trial.invalidate();
        setProperty("OrchardRadioMapState","blocked");
        return kIOReturnNotReady;
    }
    return kIOReturnSuccess;
}

public:
IOReturn powerStateWillChangeTo(IOPMPowerFlags,unsigned long,IOService *) override {
    trial.invalidate();
    return kIOPMAckImplied;
}
IOReturn powerStateDidChangeTo(IOPMPowerFlags,unsigned long,IOService *) override {
    trial.invalidate();
    return kIOPMAckImplied;
}
bool willTerminate(IOService *p,IOOptionBits flags) override {
    trial.invalidate();
    return IOService::willTerminate(p,flags);
}
void stop(IOService *p) override {
    trial.invalidate();
    p->deRegisterInterestedDriver(this);
    IOService::stop(p);
}
