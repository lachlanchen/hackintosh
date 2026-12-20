// SPDX-License-Identifier: GPL-2.0-only
// Included inside OrchardFrontVideo. The service lock also protects the
// stream owner, the IR ticket, and the transition to a sealed camera.
uint64_t mapEpoch=1;
bool checked=false;
#ifdef ORCHARD_INDEPENDENT_VIDEO
// Keep offline true: the legacy still, probe and map controls stay closed.
// Only the signed RGB read or an opt-in white-indicator request can check the map.
bool videoPermitted() const {
    return checked && offline && mapCurrent() && !sleeping && !isInactive();
}
bool prepareColor() {
    if (checked) return videoPermitted();
    if (!mapCurrent() || !offline || sleeping || isInactive() || streamOwner || live.pci ||
        live.dev.master || live.dev.mapping || live.dev.quarantine || live.station ||
        patternReady || previewPending || preview.deadline() || getProperty("InfraredPreviewDeadlineUS"))
        return false;
    auto pci=OSDynamicCast(IOPCIDevice,getProvider());
    if (!pci || !mapHost(*pci) || !mapCurrent() || isInactive() || getProvider()!=pci ||
        !setProperty("OrchardCameraMapState","rgb-ready")) {
        expireMaps();
        setProperty("OrchardCameraMapState","blocked");
        return false;
    }
    checked=true;
    return videoPermitted();
}
#ifdef ORCHARD_INDEPENDENT_IR
// The root indicator test and one-use CMIO ticket share the RGB lock,
// but not its stream or its shutdown flag. A failed shutdown revokes both.
bool passiveFault=false;
uint64_t pulseAt=0;
bool &infraredInterlock() { return passiveFault; }
bool recentIndicator(uint64_t now) const {
    return indicatorUsed && indicatorCycled && pulseAt && now>=pulseAt &&
        now!=UINT64_MAX && now-pulseAt<60000000;
}
bool infraredReady() {
    auto pci=OSDynamicCast(IOPCIDevice,getProvider());
    return videoPermitted() && !passiveFault && !streamOwner && !live.pci &&
        !live.dev.master && !live.dev.mapping && !live.dev.quarantine && !live.station &&
        pci && !pci->isInactive() && !pci->isOpen() && !(pci->configRead16(kIOPCIConfigCommand)&~0x402u);
}
bool preparePassive() {
    return !isOpen() && !passiveFault && !indicatorUsed && !infraredUsed && !indicatorCycled && !pulseAt &&
        !patternReady && !previewPending && !preview.deadline() && !getProperty("InfraredPreviewDeadlineUS") &&
        prepareColor() && infraredReady();
}
IOReturn endInfrared(IOReturn result) {
    if (infraredReady()) return result;
    expireMaps();
    cancelPattern();
    setProperty("OrchardCameraMapState","blocked");
    return kIOReturnNotReady;
}
#endif
#elif defined(ORCHARD_STATION_VIDEO)
bool sealedForStation=false;
orchard::fusion::StationVideo stationVideo;

// Only readLive may use this grant. The seal on IR and all other controls
// remains permanent and the station must own a different device domain.
IOReturn resumeColor() {
    using namespace orchard::fusion;
    if (!lock || !IOLockTryLock(lock)) return kIOReturnBusy;
    const auto perform=[&]() -> IOReturn {
        auto pci=OSDynamicCast(IOPCIDevice,getProvider());
        if (!sealedForStation || !checked || !offline || !mapCurrent() || live.station ||
            !pci || pci->isInactive() || pci->isOpen() || sleeping || isInactive() || isOpen() ||
            streamOwner || live.pci || live.dev.master || live.dev.mapping || live.dev.quarantine ||
            patternReady || previewPending || preview.deadline() || getProperty("InfraredPreviewDeadlineUS") ||
            !same(*this,"OrchardCameraMapState","sealed") || !gpuReleased()) return kIOReturnNotReady;
        sealedForStation=false;
        if (!stationVideo.acquire() || !gpuReleased() || !stationVideo.current() ||
            !mapCurrent() || isInactive() || isOpen() || getProvider()!=pci ||
            pci->isInactive() || pci->isOpen() || !setProperty("OrchardCameraMapState","rgb-ready") ||
            !mapCurrent() || !stationVideo.current()) {
            stationVideo.drop();
            expireMaps();
            setProperty("OrchardCameraMapState","blocked");
            return kIOReturnNotReady;
        }
        live.station=&stationVideo;
        return kIOReturnSuccess;
    };
    const auto result=perform();
    IOLockUnlock(lock);
    return result;
}
bool videoPermitted() {
    return mapCurrent() && (!offline || (live.station && live.station->current()));
}
#endif

bool mapCurrent() const { return __atomic_load_n(&mapEpoch,__ATOMIC_ACQUIRE)==1; }
void expireMaps() { __atomic_store_n(&mapEpoch,0,__ATOMIC_RELEASE); }

bool mapHost(IOPCIDevice &pci) {
    const auto id=pci.getRegistryEntryID();
    if (!id || pci.isInactive() || pci.isOpen() || pci.getProperty("iommu-parent") ||
        pci.getProperty("IOPCIUseDeviceMapper") || !mapCurrent()) return false;
    const auto command=pci.configRead16(kIOPCIConfigCommand);
    if ((command&~0x402u) || !pci.open(this)) return false;
    const bool ok=pci.configRead16(kIOPCIConfigCommand)==command &&
        orchard::cio2::checkMaps(pci,*this,mapEpoch)==orchard::cio2::Result::passed;
    if (!pci.isOpen(this)) return false;
    pci.close(this);
    return ok && mapCurrent() && !pci.isInactive() && !pci.isOpen() && getProvider()==&pci &&
        pci.getRegistryEntryID()==id && pci.configRead16(kIOPCIConfigCommand)==command;
}

#ifndef ORCHARD_INDEPENDENT_VIDEO
bool completeIR() {
    using namespace orchard::fusion;
#ifdef ORCHARD_IR_EXPIRED_SEAL
    // Seal is the only escape from an unused grant. Compare the private
    // ticket and its published deadline under the same lock as readInfrared.
    const auto until=preview.deadline();
    if (until || same(*this,"InfraredPreviewStatus","armed")) {
        const auto now=oc_now_us();
        return until && now>=until && now!=UINT64_MAX && previewPending &&
            !patternReady && !indicatorCycled && indicatorUsed && infraredUsed &&
            orchard::fusion::number(*this,"InfraredPreviewDeadlineUS",until) &&
            same(*this,"InfraredPreviewStatus","armed") &&
            same(*this,"InfraredLightStatus","white indicator GPIO cycled") &&
            same(*this,"InfraredIDStatus","OV7251 standby; SC_REG5 zero") &&
            same(*this,"InfraredPatternStatus","OV7251 vertical bars verified");
    }
    if (getProperty("InfraredPreviewDeadlineUS")) return false;
#endif
    if (!indicatorUsed) return !infraredUsed;
    return infraredUsed && same(*this,"InfraredLightStatus","white indicator GPIO cycled") &&
        same(*this,"InfraredIDStatus","OV7251 standby; SC_REG5 zero") &&
        same(*this,"InfraredPatternStatus","OV7251 vertical bars verified") &&
        (same(*this,"InfraredPreviewStatus","passive exposure stopped") ||
         same(*this,"InfraredPreviewStatus","tested"));
}

IOReturn mapRequest(bool seal) {
    using namespace orchard::fusion;
    if (!lock || !IOLockTryLock(lock)) return kIOReturnBusy;
    const auto perform=[&]() -> IOReturn {
        if (!mapCurrent() || sleeping || isInactive() || isOpen() || streamOwner || live.pci ||
            live.dev.master || live.dev.quarantine || live.dev.mapping ||
            checked!=seal || offline==seal || !gpuReleased()) return kIOReturnNotReady;
        auto pci=OSDynamicCast(IOPCIDevice,getProvider());
        if (!pci || pci->isInactive() || pci->isOpen()) return kIOReturnNotReady;
        if (seal) {
            if (!completeIR()) return kIOReturnNotReady;
#ifdef ORCHARD_IR_EXPIRED_SEAL
            const bool pending=previewPending;
#endif
            offline=true;
            cancelPattern();
#ifdef ORCHARD_IR_EXPIRED_SEAL
            if (!mapCurrent() || isInactive() || pci->isInactive() || pci->isOpen() ||
                previewPending || preview.deadline() || getProperty("InfraredPreviewDeadlineUS") ||
                (pending && !same(*this,"InfraredPreviewStatus","expired")))
                return kIOReturnNotReady;
#endif
            if (!setProperty("OrchardCameraMapState","sealed")) return kIOReturnNoMemory;
#ifdef ORCHARD_STATION_VIDEO
            sealedForStation=true;
#endif
            return kIOReturnSuccess;
        }
        checked=true;
        if (!setProperty("OrchardCameraMapState","checking")) return kIOReturnNoMemory;
        if (!mapHost(*pci) || !gpuReleased() || !mapCurrent() || isInactive() || isOpen() ||
            !setProperty("OrchardCameraMapState","host-checked-and-released")) {
            setProperty("OrchardCameraMapState","blocked");
            return kIOReturnNotReady;
        }
        offline=false;
        return kIOReturnSuccess;
    };
    const auto result=perform();
    IOLockUnlock(lock);
    return result;
}
#endif
