// SPDX-License-Identifier: GPL-2.0-only
// Included inside the plain IOService, before the Wi-Fi family matches.
orchard::fusion::RadioPhase trial;

#ifdef ORCHARD_DOMAIN_LEASE
orchard::DomainLease<IOMapper> parentLease;

uint64_t parentID(IOPCIDevice &pci,bool first=false) {
    OSObject *property=pci.copyProperty("iommu-parent");
    if (!property) return parentLease.live() ? UINT64_MAX : 0;
    auto mapper=OSDynamicCast(IOMapper,property);
    uint64_t result=UINT64_MAX;
    if (mapper && !mapper->isInactive() && mapper->metaCast("AppleVTDDeviceMapper") &&
        mapper->getPageSize()==4096 && mapper!=__atomic_load_n(&IOMapper::gSystem,__ATOMIC_ACQUIRE) &&
        (first ? parentLease.acquire(*mapper) : parentLease.same(*mapper)))
        result=mapper->getRegistryEntryID();
    property->release();
    return result;
}
#else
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
#endif

void invalidateTrial() {
    trial.invalidate();
#ifdef ORCHARD_DOMAIN_LEASE
    parentLease.retire();
#endif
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
#ifdef ORCHARD_DOMAIN_LEASE
        !trial.finish(id,parentID(pci,true))) {
#else
        !trial.finish(id,parentID(pci))) {
#endif
        invalidateTrial();
        setProperty("OrchardRadioMapState","blocked");
        return kIOReturnNotReady;
    }
    return kIOReturnSuccess;
}

public:
IOReturn powerStateWillChangeTo(IOPMPowerFlags,unsigned long,IOService *) override {
    invalidateTrial();
    return kIOPMAckImplied;
}
IOReturn powerStateDidChangeTo(IOPMPowerFlags,unsigned long,IOService *) override {
    invalidateTrial();
    return kIOPMAckImplied;
}
bool willTerminate(IOService *p,IOOptionBits flags) override {
    invalidateTrial();
    return IOService::willTerminate(p,flags);
}
void stop(IOService *p) override {
    invalidateTrial();
    p->deRegisterInterestedDriver(this);
    IOService::stop(p);
}
