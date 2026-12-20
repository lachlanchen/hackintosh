// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerTarget.h"
#include "PeerHome.h"
#ifndef ORCHARD_PEER_CORE
#error "The station-only controller has no peer feature"
#endif

namespace orchard::wifi {
#ifdef ORCHARD_PEER_STANDBY
// The radio must be allowed on the 2.4 GHz social channel. No tuned
// channel is implied and no slot or 5 GHz capability is granted here.
inline bool peerBandAllowed(const uint8_t (&country)[2],const uint8_t (&channels)[166]) {
    return country[0]>='A' && country[0]<='Z' && country[1]>='A' && country[1]<='Z' &&
        channels[6]==1;
}
#endif
// Capability 32 invites a virtual-interface request. Capability 29
// permits 5 GHz slots. This experiment only offers home-channel overlap,
// never an off-channel visit. Do not relax a passive/DFS restriction.
inline bool eligiblePeer(unsigned home,const uint8_t (&country)[2],
                         const uint8_t (&channels)[166]) {
    return orchard_home_primary(home) &&
        country[0]>='A' && country[0]<='Z' && country[1]>='A' && country[1]<='Z' &&
        channels[6]==1 && channels[home]==1;
}
inline void addPeerCapability(unsigned home,const uint8_t (&country)[2],
                              const uint8_t (&channels)[166],uint8_t (&bits)[19]) {
    if (!eligiblePeer(home,country,channels)) return;
    bits[4]|=1;
    if (home!=6) bits[3]|=0x20;
}
}
