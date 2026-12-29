// SPDX-License-Identifier: GPL-2.0-only
// Give the station worker a timestamp, never an adapter pointer to the
// registry caller. The optional wake queues that same serialized worker.
#ifdef ORCHARD_PEER_WAKE
void OrchardPeerPump::stationWorker(thread_call_t job,bool attach) {
    if (!lock || !job) return;
    IOLockLock(lock);
    if (!attach || (stationCall && stationCall!=job)) {
        retired=true;
        stationCall=nullptr;
    } else if (!retired && !closing && !providerEnding && !deferred && !isInactive() &&
               phase==Phase::fresh && !__atomic_load_n(&startStamp,__ATOMIC_ACQUIRE)) {
        stationCall=job;
    }
    IOLockUnlock(lock);
}
#endif

IOReturn OrchardPeerPump::setProperties(OSObject *value) {
    if (kauth_getuid()!=0 ||
        IOUserClient::clientHasPrivilege(current_task(),kIOClientPrivilegeAdministrator)!=kIOReturnSuccess)
        return kIOReturnNotPrivileged;
    auto *d=OSDynamicCast(OSDictionary,value);
#ifdef ORCHARD_PEER_LATE
    if (!d || d->getCount()!=1) return kIOReturnUnsupported;
    const bool start=d->getObject("StartSurfacePeerOnce")==kOSBooleanTrue;
    if (!start && d->getObject("ReadPolicyAndStationTimeOnce")!=kOSBooleanTrue)
#elif defined(ORCHARD_CHANNEL_MAP)
    if (!d || d->getCount()!=1 || d->getObject("ReadPolicyAndStationTimeOnce")!=kOSBooleanTrue)
#else
    if (!d || d->getCount()!=1 || d->getObject("ReadDualChannelPolicyOnce")!=kOSBooleanTrue)
#endif
        return kIOReturnUnsupported;
    if (!lock || isInactive() || !stationAC()) return kIOReturnNotReady;
    uint64_t now=0,empty=0;
    absolutetime_to_nanoseconds(mach_continuous_time(),&now);
    IOLockLock(lock);
#ifdef ORCHARD_PEER_LATE
    if (start) {
        const bool ready=!providerEnding && !deferred && !isInactive() && !closing &&
#ifdef ORCHARD_PEER_WAKE
            stationCall && !retired &&
#endif
#ifdef ORCHARD_PEER_ADMISSION
            entry.available() &&
#endif
            phase==Phase::fresh && now && now!=UINT64_MAX &&
            !__atomic_load_n(&policyStamp,__ATOMIC_ACQUIRE);
        const bool accepted=ready && __atomic_compare_exchange_n(&startStamp,&empty,now,false,
                                                                  __ATOMIC_RELEASE,__ATOMIC_RELAXED);
#ifdef ORCHARD_PEER_WAKE
        // Enter (or coalesce with) the existing ONCE call. Shutdown closes
        // this edge under the same lock before waiting on or freeing it.
        if (accepted) thread_call_enter(stationCall);
#endif
        IOLockUnlock(lock);
        return accepted ? kIOReturnSuccess : ready ? kIOReturnExclusiveAccess : kIOReturnNotReady;
    }
#endif
    const bool ready=!providerEnding && !deferred && !isInactive() &&
#ifdef ORCHARD_PEER_LATE
        !__atomic_load_n(&startStamp,__ATOMIC_ACQUIRE) &&
#endif
        (phase==Phase::finished || (phase==Phase::fresh && !closing)) && now && now!=UINT64_MAX;
    const bool accepted=ready && __atomic_compare_exchange_n(&policyStamp,&empty,now,false,
                                                              __ATOMIC_RELEASE,__ATOMIC_RELAXED);
    IOLockUnlock(lock);
    return accepted ? kIOReturnSuccess : ready ? kIOReturnExclusiveAccess : kIOReturnNotReady;
}

#ifdef ORCHARD_PEER_LATE
uint64_t OrchardPeerPump::pendingStart() const {
    const auto t=__atomic_load_n(&startStamp,__ATOMIC_ACQUIRE);
    return t==UINT64_MAX ? 0 : t;
}

void OrchardPeerPump::abandonStart(uint64_t grant) {
    if (grant) (void)__atomic_compare_exchange_n(&startStamp,&grant,UINT64_MAX,false,
                                                 __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
}

// No timer or saved host pointer. Consume the request on an existing
// station turn, never on login, interface publication or an old join.
bool OrchardPeerPump::claimStartLocked() {
    if (!pendingStart()) return false;
    const uint64_t requestedAt=__atomic_exchange_n(&startStamp,UINT64_MAX,__ATOMIC_ACQ_REL);
    uint64_t now=0;
    absolutetime_to_nanoseconds(mach_continuous_time(),&now);
    return requestedAt && requestedAt!=UINT64_MAX && now!=UINT64_MAX &&
#ifdef ORCHARD_PEER_ADMISSION
        now>=requestedAt && now-requestedAt<5000000000ULL && entry.arm(requestedAt);
#else
        now>=requestedAt && now-requestedAt<5000000000ULL;
#endif
}
#endif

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
