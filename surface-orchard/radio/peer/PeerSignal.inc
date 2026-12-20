// SPDX-License-Identifier: GPL-2.0-only
// Included after PeerRenew.inc, on the isolated host and its fixture.
#ifndef ORCHARD_PEER_TURNS
#error "Only the paired turn worker can accept these signals"
#endif
enum : t_u32 { ClaimRequested=1, AddressNotified=2, ClaimNotified=4 };

// The family gate never takes a pump lock. Only request a turn on the
// existing host worker. This is neither authority to send nor a frame.
void acceptedPeer(Context *host,const orchard_peer_registration &initial) {
    if (!host || !host->mainCall || !samePeerPair(host,initial)) return;
    if (!(__atomic_fetch_or(&host->peerSignal,ClaimRequested,__ATOMIC_ACQ_REL)&ClaimRequested))
        thread_call_enter(host->mainCall);
}

// After MLAN has returned. A claim may overtake the first notification.
// Coalesce it, but never consume a request that arrived during validation.
unsigned takePeerSignal(Context *host,uint64_t token) {
    if (!host) return 0;
    const auto state=__atomic_load_n(&host->peerSignal,__ATOMIC_ACQUIRE);
    if (state==AddressNotified || (state&ClaimNotified) ||
        __atomic_load_n(&host->peerRenew.observation,__ATOMIC_ACQUIRE)!=ORCHARD_MATCHED ||
        !samePeerHost(host,token) ||
        orchard_host_probe_history(&host->peerProbe,host->adapter,token)!=ORCHARD_MATCHED ||
        orchard_host_probe_history(&host->peerRenew,host->adapter,token+3)!=ORCHARD_MATCHED) return 0;
    const bool claimed=state&ClaimRequested;
    const auto bit=claimed ? ClaimNotified : AddressNotified;
    // Consume even an expired observation rather than polling its clock.
    const auto prior=__atomic_fetch_or(&host->peerSignal,bit,__ATOMIC_ACQ_REL);
    if (prior&(bit|ClaimNotified)) return 0;
    t_u64 now=0;
    if (!observationTime(host,host->peerProbe.result,token+3,now)) return 0;
    return claimed ? 2 : 1;
}
