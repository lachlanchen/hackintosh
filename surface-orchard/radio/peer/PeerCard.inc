// SPDX-License-Identifier: GPL-2.0-only
#include "PeerCapability.hpp"
IOReturn MarvellW8897Controller::getCARD_CAPABILITIES(IO80211SkywalkInterface *sender,apple80211_capability_data *p) {
    if (!p) return kIOReturnBadArgument;
    unsigned home=0;
#ifdef ORCHARD_PEER_STANDBY
    bool standby=false;
#endif
    auto *gate=getWorkQueue();
    // A direct family read can already be on the Wi-Fi thread. The
    // separate cache-load callback still requires its exact worker.
    if (sender && gate && gate->inGate() &&
#ifndef ORCHARD_CONTROLLER_PEER
        !gate->onThread() &&
#endif
        __atomic_load_n(&radioState,__ATOMIC_ACQUIRE)==1)
#ifdef ORCHARD_PEER_STANDBY
        home=peerOwner.advertisedChannel(sender,&standby);
#else
        home=peerOwner.advertisedChannel(sender);
#endif
    *p={};
    p->version=APPLE80211_VERSION;
    static_assert(APPLE80211_CAP_AES_CCM==3 && APPLE80211_CAP_WPA2==14);
    orchard::wifi::stationCapabilities(p->capabilities);
#ifdef ORCHARD_PEER_STANDBY
    if (standby && __atomic_load_n(&radioState,__ATOMIC_ACQUIRE)==1 && !isCommandProhibited(0) &&
        orchard::wifi::peerBandAllowed(countryPlan.country,countryPlan.channels))
        p->capabilities[4]|=1;
#endif
    if (home && __atomic_load_n(&radioState,__ATOMIC_ACQUIRE)==1 && !isCommandProhibited(0))
        orchard::wifi::addPeerCapability(home,countryPlan.country,countryPlan.channels,p->capabilities);
    return kIOReturnSuccess;
}
