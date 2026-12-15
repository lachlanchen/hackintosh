// SPDX-License-Identifier: GPL-2.0-only
// Callers pin Context until after return. No connect-lock acquisition
// on the IO80211 work queue and no callback into the controller here.
static bool samePeerHost(Context *host,t_ptr generation) {
    return generation && generation<=UINT32_MAX && !isShuttingDown(host) &&
        __atomic_load_n(&host->linkGeneration,__ATOMIC_ACQUIRE)==generation &&
        __atomic_load_n(&host->associated,__ATOMIC_ACQUIRE) &&
        __atomic_load_n(&host->published,__ATOMIC_ACQUIRE);
}

bool readPeer(Context *host,t_ptr generation,bool fresh,orchard_peer_registration &out) {
    if (!host || !samePeerHost(host,generation)) return false;
    const auto *p=fresh ? &host->peerRenew : &host->peerProbe;
    t_u64 now=0;
    orchard_peer_registration current{};
    if (bootTimeCallback(nullptr,&now)!=MLAN_STATUS_SUCCESS ||
        !orchard_host_probe_read(p,host->adapter,generation+(fresh?3:0),now,&current) ||
        !samePeerHost(host,generation)) return false;
    out=current;
    return true;
}

// Serialized off both work queues after the BSD attachment completed.
bool renewPeer(Context *host,t_ptr generation,t_u64 attached) {
    if (!host || !host->connectLock || !host->mainCall || !attached) return false;
    IOLockLock(host->connectLock);
    const bool armed=samePeerHost(host,generation) &&
        orchard_host_probe_renew(&host->peerRenew,&host->peerProbe,host->adapter,generation,attached);
    IOLockUnlock(host->connectLock);
    if (armed) thread_call_enter(host->mainCall);
    return armed;
}

// Gate-side checks use only atomic lifetime markers and immutable
// published results. The 100 ms registration read is not a radio lease.
bool replyPeer(Context *host,const orchard_peer_registration &initial,orchard_sync_key key,
               uint64_t &serial,orchard_sync_request *out) {
    const uint64_t token=initial.probe;
    if (!host || token>UINT32_MAX || !samePeerHost(host,token)) return false;
    auto &first=host->peerProbe;
    auto &fresh=host->peerRenew;
    const auto current=[&]() {
        return samePeerHost(host,token) &&
            orchard_host_probe_history(&first,host->adapter,token)==ORCHARD_MATCHED &&
            orchard_host_probe_history(&fresh,host->adapter,token+3)==ORCHARD_MATCHED &&
            fresh.original==&first && orchard_registration_same(&initial,&first.result) &&
            initial.sampled_ns==first.result.sampled_ns &&
            orchard_registration_renewed(&initial,&fresh.result,fresh.bound_ns);
    };
    t_u64 now=0;
    return current() && bootTimeCallback(nullptr,&now)==MLAN_STATUS_SUCCESS && current() &&
        orchard_reply(&fresh.publication,&fresh.result,key,now,&serial,out) && current();
}
