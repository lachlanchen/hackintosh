// SPDX-License-Identifier: GPL-2.0-only
// Called only by OrchardInfra under fFirmwareLock, not from a completion.
unsigned requestAddress(Context *host,const unsigned char *requested) {
    if (!host || !host->adapter || !host->mainCall || isShuttingDown(host) ||
        !host->connectLock || !host->scanLock || !requested ||
        !__atomic_load_n(&host->initComplete,__ATOMIC_ACQUIRE) ||
        !orchard::wifi::address(requested)) return 2;
    IOLockLock(host->scanLock);
    const bool scanning=host->scanPhase==1 || host->scanResultPhase==1 ||
        (host->scanPhase==2 && !host->scanResultPhase && host->scanStatus==MLAN_STATUS_SUCCESS);
    IOLockUnlock(host->scanLock);
    IOLockLock(host->connectLock);
    const bool joining=host->connectPending || (host->connectPhase>=1 && host->connectPhase<=10);
    IOLockUnlock(host->connectLock);
    if (scanning || joining || __atomic_load_n(&host->associated,__ATOMIC_ACQUIRE) ||
        __atomic_load_n(&host->published,__ATOMIC_ACQUIRE) ||
        __atomic_load_n(&host->leavePending,__ATOMIC_ACQUIRE) ||
        host->power.state()!=RadioPower::idle || host->address.state()!=StationAddress::idle) return 1;
    memcpy(host->address.expected,requested,MLAN_MAC_ADDR_LENGTH);
    host->address.issue(host->adapter,host->mainCall,true);
    return 0;
}

int addressResult(Context *host) {
    if (!host || !host->adapter || !host->mainCall || isShuttingDown(host)) return -2;
    return host->address.poll(host->adapter,host->mainCall);
}
