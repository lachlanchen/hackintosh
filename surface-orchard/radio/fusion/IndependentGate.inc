// SPDX-License-Identifier: GPL-2.0-only
// Included only in the automatic mapped station build, inside OrchardNativeGate.
// Do not open a camera, consult a GTX report, or wait for a user session.
orchard::radio::IndependentBoot boot;
thread_call_t bootCall=nullptr;

static void startup(thread_call_param_t owner,thread_call_param_t) {
    auto self=static_cast<OrchardNativeGate *>(owner);
    if (!self || self->isInactive() || !self->trial.live()) return;
    auto parent=self->copyParentEntry(gIOServicePlane);
    auto device=OSDynamicCast(IOPCIDevice,parent);
    const auto id=device ? device->getRegistryEntryID() : 0;
    // Only wait on AC enumeration, before touching the device. There is
    // exactly one dispatch and no requeue path during stop or power change.
    for (unsigned i=0;i<20 && self->trial.live() && !self->isInactive() && !stationAC();++i)
        IOSleep(250);
    const auto current=[&]() {
        return id && self->trial.live() && !self->isInactive() && device && !device->isInactive() &&
            self->getProvider()==device && id==device->getRegistryEntryID() && !device->isOpen() &&
            !device->getProperty("orchard,native-wifi-ready") && !self->getProperty("OrchardClassMismatch") &&
            !differentClass() && stationAC() && self->trial.live();
    };
    const bool started=self->boot.start(current,[&]() {
        return surfaceRadio(device) && !device->getProperty("iommu-parent") &&
            self->checkMap(*device)==kIOReturnSuccess;
    },[&]() {
        if (!surfaceRadio(device,true) || !self->retained(*device,false) ||
            !self->trial.claimMapped(id,self->parentID(*device)) || !current() ||
            !self->retained(*device,true)) return false;
        UInt8 one=1;
        if (!device->setProperty("orchard,native-wifi-ready",&one,1) ||
            !self->retained(*device,true) || !self->setProperty("OrchardNativeState","matching"))
            return false;
        device->registerService(kIOServiceAsynchronous);
        return true;
    });
    if (!started) {
        self->invalidateTrial();
        self->setProperty("OrchardNativeState","startup-blocked");
    }
    OSSafeReleaseNULL(parent);
}

bool scheduleBoot(IOPCIDevice &pci) {
    if (!trial.live() || isInactive() || pci.getProperty("OrchardStationBootConsumed") ||
        !setProperty("OrchardBootPolicy","independent-ac-v1") ||
        !pci.setProperty("OrchardStationBootConsumed",kOSBooleanTrue)) return false;
    bootCall=thread_call_allocate(startup,this);
    if (!bootCall) return false;
    uint64_t deadline=0;
    clock_interval_to_deadline(4500,kMillisecondScale,&deadline);
    thread_call_enter_delayed(bootCall,deadline);
    return true;
}

void drainBoot() {
    boot.stop();
    if (bootCall) {
        thread_call_cancel_wait(bootCall);
        thread_call_free(bootCall);
        bootCall=nullptr;
    }
}
