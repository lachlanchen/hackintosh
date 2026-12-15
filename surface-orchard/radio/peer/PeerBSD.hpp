// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerCreate.hpp"

namespace orchard::wifi {
// Borrow only while the controller gate pins both Skywalk objects AND
// their BSD attachments. Do not discover or adopt an unrelated awdl0.
inline bool inspectPeer(IO80211Controller *card,IO80211SkywalkInterface *sta,
                        IO80211AWDLProtocol *peer,PeerPortReport &result) {
    auto current=[&]() {
        return card && sta && peer && sta!=peer && !card->isInactive() &&
            !sta->isInactive() && !peer->isInactive() && !card->isCommandProhibited(0) &&
            sta->getController()==card && peer->getController()==card &&
            sta->getInterfaceRole()==1 && peer->getInterfaceRole()==APPLE80211_VIF_AWDL;
    };
    if (!current()) return false;
    auto first=sta->getBSDInterface(),second=peer->getBSDInterface();
    if (!first || !second || first==second) return false;
    const char *stationPrefix=ifnet_name(first),*peerPrefix=ifnet_name(second);
    if (!stationPrefix || !peerPrefix || strcmp(stationPrefix,"en") || strcmp(peerPrefix,"awdl") ||
        ifnet_addrlen(first)!=6 || ifnet_addrlen(second)!=6) return false;
    PeerPortReport observed{};
    observed.station=sta->getRegistryEntryID();
    observed.peer=peer->getRegistryEntryID();
    observed.stationIndex=ifnet_index(first);
    observed.peerIndex=ifnet_index(second);
    observed.unit=ifnet_unit(second);
    const int length=snprintf(observed.name,sizeof(observed.name),"%s%u",peerPrefix,observed.unit);
    const char *live=peer->getBSDName();
    if (length<1 || unsigned(length)>=sizeof(observed.name) || !live ||
        strncmp(live,observed.name,sizeof(observed.name)) ||
        ifnet_lladdr_copy_bytes(first,observed.stationMac,6) ||
        ifnet_lladdr_copy_bytes(second,observed.peerMac,6) || !current() ||
        sta->getBSDInterface()!=first || peer->getBSDInterface()!=second ||
        ifnet_index(first)!=observed.stationIndex || ifnet_index(second)!=observed.peerIndex ||
        ifnet_unit(second)!=observed.unit) return false;
    result=observed;
    return true;
}
}
