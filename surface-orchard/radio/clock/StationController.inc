// SPDX-License-Identifier: GPL-2.0-only
IOReturn MarvellW8897Controller::stationTimebase(bool begin,uint64_t *out)
{
    if (!fFirmwareLock || isInactive()) return kIOReturnNotReady;
    IOLockLock(fFirmwareLock);
    unsigned long long result[4]={};
    const bool ok=!isInactive() && !__atomic_load_n(&fStopping,__ATOMIC_ACQUIRE) &&
        fMlanInitStarted && fMlanContext && fPCIDevice && getProvider()==fPCIDevice &&
        marked(fPCIDevice,"orchard,station-clock") && fDomain.current() &&
        MarvellW8897MlanHost::stationTimebase(fMlanContext,begin,begin ? nullptr : result) &&
        fDomain.current();
    IOLockUnlock(fFirmwareLock);
    if (ok && out) for (unsigned i=0;i<4;++i) out[i]=result[i];
    return ok ? kIOReturnSuccess : kIOReturnNotReady;
}
