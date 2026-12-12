// SPDX-License-Identifier: GPL-2.0-only
// Included inside MarvellW8897MlanHost; caller owns the controller firmware lock.
int getPlan(Context *host, unsigned char (&channels)[166], unsigned char (&country)[2])
{
    if (!host || !host->adapter || isShuttingDown(host) ||
        !__atomic_load_n(&host->initComplete,__ATOMIC_ACQUIRE)) return -1;
    bzero(channels,sizeof(channels));
    return orchard_radio_plan(host->adapter,channels,country);
}

bool copyBeacon(Context *host, unsigned index, orchard::wifi::Beacon &out, unsigned &count)
{
    count=0;
    if (!host || !host->scanLock || isShuttingDown(host)) return false;
    IOLockLock(host->scanLock);
    const bool valid=host->sitesValid && host->scanPhase==2 && host->scanResultPhase==2 &&
                     host->scanStatus==MLAN_STATUS_SUCCESS && host->siteCount<=orchard::wifi::MaxSites;
    if (valid) {
        count=host->siteCount;
        if (index<count) out=host->sites[index];
    }
    IOLockUnlock(host->scanLock);
    return valid;
}

// A scan RSSI is not evidence of a beacon on the new association. Only consume
// a completed, post-authorization RSSI command from this connection generation.
int beaconSignal(Context *host, bool query)
{
    if (!host || !host->adapter || !host->connectLock || isShuttingDown(host)) return 0;
    IOLockLock(host->connectLock);
    const bool ready=host->connectPhase==11 && !host->connectPending &&
        __atomic_load_n(&host->associated,__ATOMIC_ACQUIRE) &&
        __atomic_load_n(&host->authorized,__ATOMIC_ACQUIRE);
    const unsigned generation=__atomic_load_n(&host->linkGeneration,__ATOMIC_ACQUIRE);
    IOLockUnlock(host->connectLock);
    if (!ready) return 0;
    const unsigned phase=__atomic_load_n(&host->signalPhase,__ATOMIC_ACQUIRE);
    if (phase==1) return 0;
    if (phase) {
        __atomic_store_n(&host->signalPhase,0U,__ATOMIC_RELEASE);
        const int value=host->signalData.param.signal.bcn_rssi_last;
        return phase==2 && host->signalGeneration==generation && value>=-127 && value<0 ? value : 0;
    }
    if (!query) return 0;
    auto &req=host->signalRequest;
    bzero(&req,sizeof(req));
    bzero(&host->signalData,sizeof(host->signalData));
    req.req_id=MLAN_IOCTL_GET_INFO;
    req.action=MLAN_ACT_GET;
    req.pbuf=reinterpret_cast<t_u8*>(&host->signalData);
    req.buf_len=sizeof(host->signalData);
    host->signalData.sub_command=MLAN_OID_GET_SIGNAL;
    host->signalData.param.signal.selector=BCN_RSSI_LAST_MASK;
    host->signalGeneration=generation;
    __atomic_store_n(&host->signalPhase,1U,__ATOMIC_RELEASE);
    const auto result=mlan_ioctl(host->adapter,&req);
    if (result==MLAN_STATUS_PENDING) thread_call_enter(host->mainCall);
    else __atomic_store_n(&host->signalPhase,result==MLAN_STATUS_SUCCESS ? 2U : 3U,__ATOMIC_RELEASE);
    return 0;
}

bool publishLink(Context *host, const unsigned char* bssid)
{
    if (!host || !host->connectLock || isShuttingDown(host)) return false;
    IOLockLock(host->connectLock);
    const bool ok=bssid && host->connectPhase==11 && !host->connectPending &&
        !memcmp(host->fixedBssid,bssid,6) &&
        __atomic_load_n(&host->associated,__ATOMIC_ACQUIRE) &&
        __atomic_load_n(&host->authorized,__ATOMIC_ACQUIRE);
    __atomic_store_n(&host->published,ok ? 1U : 0U,__ATOMIC_RELEASE);
    IOLockUnlock(host->connectLock);
    if (host->networkCall) thread_call_enter(host->networkCall);
    return ok;
}

void cancelBeforeAssociation(Context *host)
{
    if (!host || !host->connectLock || isShuttingDown(host)) return;
    IOLockLock(host->connectLock);
    // Once BSS_START has been submitted it may still connect. Keep waiting for
    // that result so the station can disassociate without publishing it.
    const unsigned phase=host->connectPhase;
    if ((phase>=1 && phase<9) || (phase==9 && !host->connectPending)) {
        host->connectPhase=12;
        host->connectStatus=MLAN_STATUS_FAILURE;
        bzero(host->connectPassphrase,sizeof(host->connectPassphrase));
        if (!host->connectPending) bzero(&host->connectSecurity,sizeof(host->connectSecurity));
    }
    IOLockUnlock(host->connectLock);
}

unsigned requestPower(Context *host,bool on)
{
    if (!host || !host->adapter || !host->connectLock || !host->scanLock || isShuttingDown(host)) return 2;
    IOLockLock(host->scanLock);
    const bool scanning=host->scanPhase==1 || host->scanResultPhase==1 ||
        (host->scanPhase==2 && !host->scanResultPhase && host->scanStatus==MLAN_STATUS_SUCCESS);
    IOLockUnlock(host->scanLock);
    if (scanning) return 1;
    IOLockLock(host->connectLock);
    const bool joining=host->connectPending || (host->connectPhase>=1 && host->connectPhase<=10);
    IOLockUnlock(host->connectLock);
    if (joining || __atomic_load_n(&host->associated,__ATOMIC_ACQUIRE) ||
        __atomic_load_n(&host->leavePending,__ATOMIC_ACQUIRE) ||
        __atomic_load_n(&host->powerPhase,__ATOMIC_ACQUIRE)) return 1;
    auto &req=host->powerRequest;
    bzero(&req,sizeof(req));
    bzero(&host->powerData,sizeof(host->powerData));
    req.action=MLAN_ACT_SET;
    req.req_id=MLAN_IOCTL_RADIO_CFG;
    req.pbuf=reinterpret_cast<t_u8*>(&host->powerData);
    req.buf_len=sizeof(host->powerData);
    host->powerData.sub_command=MLAN_OID_RADIO_CTRL;
    host->powerData.param.radio_on_off=on ? 1 : 0;
    __atomic_store_n(&host->powerPhase,1U,__ATOMIC_RELEASE);
    const auto rc=mlan_ioctl(host->adapter,&req);
    if (rc==MLAN_STATUS_PENDING) thread_call_enter(host->mainCall);
    else __atomic_store_n(&host->powerPhase,rc==MLAN_STATUS_SUCCESS ? 2U : 3U,__ATOMIC_RELEASE);
    return 0;
}

int powerResult(Context *host)
{
    if (!host || !host->adapter || isShuttingDown(host)) return -2;
    const unsigned phase=__atomic_load_n(&host->powerPhase,__ATOMIC_ACQUIRE);
    if (phase==1) return -1;
    int result=-2;
    if (phase==2 && host->powerData.param.radio_on_off<=1)
        result=static_cast<int>(host->powerData.param.radio_on_off);
    __atomic_store_n(&host->powerPhase,0U,__ATOMIC_RELEASE);
    return result;
}

unsigned disconnect(Context *host)
{
    if (!host || !host->adapter || !host->connectLock || isShuttingDown(host)) return 2;
    if (!__atomic_load_n(&host->associated,__ATOMIC_ACQUIRE)) return 0;
    if (__atomic_exchange_n(&host->leavePending,1U,__ATOMIC_ACQ_REL)) return 1;
    auto &req=host->leaveRequest;
    bzero(&req,sizeof(req));
    bzero(&host->leaveBss,sizeof(host->leaveBss));
    req.action=MLAN_ACT_SET;
    req.req_id=MLAN_IOCTL_BSS;
    req.pbuf=reinterpret_cast<t_u8*>(&host->leaveBss);
    req.buf_len=sizeof(host->leaveBss);
    host->leaveBss.sub_command=MLAN_OID_BSS_STOP;
    const mlan_status result=mlan_ioctl(host->adapter,&req);
    if (result==MLAN_STATUS_PENDING) {
        thread_call_enter(host->mainCall);
        return 0;
    }
    __atomic_store_n(&host->leavePending,0U,__ATOMIC_RELEASE);
    return result==MLAN_STATUS_SUCCESS ? 0 : 3;
}
