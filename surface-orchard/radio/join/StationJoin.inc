// SPDX-License-Identifier: GPL-2.0-only
// Only counters and driver-defined states leave the serial station queue.
IOReturn OrchardInfra::record(Step step,IOReturn result) {
    joins.step=static_cast<uint32_t>(step);
    joins.result=static_cast<uint32_t>(result);
    static_assert(sizeof(joins)==11*sizeof(uint32_t));
    if (!stopped && card) card->setProperty("OrchardJoinTotals",&joins,sizeof(joins));
    return result;
}

IOReturn OrchardInfra::changeAddress(const uint8_t *requested) {
    ++joins.addresses;
    auto update=AirportWCL::planMacUpdate(activeMac,requested,sizeof(activeMac),false);
    if (update==AirportWCL::MacUpdate::Invalid ||
        (!(requested[0]&2) && memcmp(requested,mac,sizeof(mac))))
        return record(Step::address,kIOReturnBadArgument);
    if (phase==Phase::failed) return record(Step::address,kIOReturnNotReady);
    if (update==AirportWCL::MacUpdate::Unchanged) return record(Step::address,kIOReturnSuccess);
    if (!published || __atomic_load_n(&card->radioState,__ATOMIC_ACQUIRE)!=1)
        return record(Step::address,kIOReturnNotReady);
    if (announcing || up || phase!=Phase::idle || offAfterLeave)
        return record(Step::address,kIOReturnBusy);

    // WCL consumes the result synchronously. Interrupts use fMlanWorkLoop,
    // and MLAN dispatch and completion use independent thread calls. Never
    // sleep with fFirmwareLock, connectLock or scanLock held.
    const auto limit=afterMS(400);
    IOLockLock(card->fFirmwareLock);
    auto rc=mlanResult(MarvellW8897MlanHost::requestAddress(card->fMlanContext,requested));
    IOLockUnlock(card->fFirmwareLock);
    if (rc) return record(Step::address,rc);
    ++joins.writes;
    rc=kIOReturnTimeout;
    for (unsigned i=0;i<400 && mach_absolute_time()<limit;++i) {
        if (card->isCommandProhibited(0)) { rc=kIOReturnOffline; break; }
        IOLockLock(card->fFirmwareLock);
        int state=mach_absolute_time()<limit ?
            MarvellW8897MlanHost::addressResult(card->fMlanContext) : -1;
        IOLockUnlock(card->fFirmwareLock);
        if (mach_absolute_time()>=limit) break;
        if (!state) {
            memcpy(activeMac,requested,sizeof(activeMac));
            ++joins.verified;
            return record(Step::readback,kIOReturnSuccess);
        }
        if (state!=-1) { rc=kIOReturnError; break; }
        IOSleep(1);
    }
    // A timeout does not return ownership of a request or prove what the
    // firmware is using. Do not let a subsequent scan/join reuse this station.
    ++joins.faults;
    phase=Phase::failed;
    window={};
    __atomic_store_n(&card->radioState,-1,__ATOMIC_RELEASE);
    return record(Step::readback,rc);
}
