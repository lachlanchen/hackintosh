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
    const auto live=[&]() {
        return id && self->trial.live() && !self->isInactive() && device && !device->isInactive() &&
            self->getProvider()==device && id==device->getRegistryEntryID();
    };
    const auto current=[&]() {
        return live() && !device->isOpen() &&
            !device->getProperty("orchard,native-wifi-ready") && !self->getProperty("OrchardClassMismatch") &&
            !differentClass() && stationAC() && self->trial.live();
    };
    self->setProperty("OrchardStartupCheck","waiting-ac");
    const bool ready=self->boot.waitForAC(live,stationAC,[]{ IOSleep(250); });
    const char *step=ready ? "preflight" : live() ? "ac-timeout" : "provider-lost";
    const bool started=ready && self->boot.start(current,[&]() {
        step="pci-identity";
        if (!surfaceRadio(device)) return false;
        step="mapper-present";
        if (device->getProperty("iommu-parent")) return false;
        step="map";
        if (self->checkMap(*device)!=kIOReturnSuccess) return false;
        step="post-map";
        return true;
    },[&]() {
        step="mapped-claim";
        if (!surfaceRadio(device,true) || !self->retained(*device,false) ||
            !self->trial.claimMapped(id,self->parentID(*device)) || !current() ||
            !self->retained(*device,true)) return false;
        step="publish";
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
    self->setProperty("OrchardStartupCheck",started ? "matched" : step);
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
