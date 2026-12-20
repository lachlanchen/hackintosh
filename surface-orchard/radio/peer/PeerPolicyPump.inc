// SPDX-License-Identifier: GPL-2.0-only
// Only hand a timestamp to the already scheduled station worker. The
// registry caller never owns an adapter pointer or wakes the radio.
IOReturn OrchardPeerPump::setProperties(OSObject *value) {
    if (kauth_getuid()!=0 ||
        IOUserClient::clientHasPrivilege(current_task(),kIOClientPrivilegeAdministrator)!=kIOReturnSuccess)
        return kIOReturnNotPrivileged;
    auto *d=OSDynamicCast(OSDictionary,value);
#ifdef ORCHARD_CHANNEL_MAP
    if (!d || d->getCount()!=1 || d->getObject("ReadPolicyAndStationTimeOnce")!=kOSBooleanTrue)
#else
    if (!d || d->getCount()!=1 || d->getObject("ReadDualChannelPolicyOnce")!=kOSBooleanTrue)
#endif
        return kIOReturnUnsupported;
    if (!lock || isInactive() || !stationAC()) return kIOReturnNotReady;
    uint64_t now=0,empty=0;
    absolutetime_to_nanoseconds(mach_continuous_time(),&now);
    IOLockLock(lock);
    const bool ready=!providerEnding && !deferred && !isInactive() &&
        (phase==Phase::finished || (phase==Phase::fresh && !closing)) && now && now!=UINT64_MAX;
    const bool accepted=ready && __atomic_compare_exchange_n(&policyStamp,&empty,now,false,
                                                              __ATOMIC_RELEASE,__ATOMIC_RELAXED);
    IOLockUnlock(lock);
    return accepted ? kIOReturnSuccess : ready ? kIOReturnExclusiveAccess : kIOReturnNotReady;
}

uint64_t OrchardPeerPump::takePolicy() {
    uint64_t stamp=__atomic_load_n(&policyStamp,__ATOMIC_ACQUIRE);
    if (!stamp || stamp==UINT64_MAX || isInactive()) return 0;
    IOLockLock(lock);
    const bool valid=!providerEnding && !deferred && !isInactive() &&
        (phase==Phase::finished || (phase==Phase::fresh && !closing));
    const bool claimed=__atomic_compare_exchange_n(&policyStamp,&stamp,UINT64_MAX,false,
                                                  __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
    IOLockUnlock(lock);
    return claimed && valid ? stamp : 0;
}
