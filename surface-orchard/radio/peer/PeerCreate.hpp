// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerRegistration.h"

namespace orchard::wifi {
static_assert(sizeof(apple80211_virt_if_create_data)==32 &&
    __builtin_offsetof(apple80211_virt_if_create_data,mac)==4 &&
    __builtin_offsetof(apple80211_virt_if_create_data,role)==12 &&
    __builtin_offsetof(apple80211_virt_if_create_data,bsd_name)==16 &&
    sizeof(apple80211_virt_if_create_data::bsd_name)==16 && APPLE80211_VIF_AWDL==6,
    "Require reviewed 24G720 VIRTUAL_IF_CREATE");

struct PeerPortReport {
    uint64_t station,peer;
    uint32_t stationIndex,peerIndex,unit;
    uint8_t stationMac[6],peerMac[6];
    char name[16];

    bool matches(const orchard_peer_registration &r) const {
#ifdef ORCHARD_PEER_STANDBY
        return matchesAddress(r.local);
    }
    bool matchesAddress(const uint8_t (&local)[2][6]) const {
        if (!station || !peer || station==peer || !stationIndex || !peerIndex ||
            stationIndex==peerIndex || __builtin_memcmp(stationMac,local[0],6) ||
            __builtin_memcmp(peerMac,local[1],6) ||
#else
        if (!station || !peer || station==peer || !stationIndex || !peerIndex ||
            stationIndex==peerIndex || __builtin_memcmp(stationMac,r.local[0],6) ||
            __builtin_memcmp(peerMac,r.local[1],6) ||
#endif
            __builtin_memcmp(name,"awdl",4) || !name[4] || (name[4]=='0' && name[5])) return false;
        uint64_t number=0;
        unsigned i=4;
        for (;i<sizeof(name) && name[i];++i) {
            if (name[i]<'0' || name[i]>'9') return false;
            number=10*number+unsigned(name[i]-'0');
            if (number>0x7fffffffu) return false;
        }
        if (i==sizeof(name) || number!=unit) return false;
        for (;i<sizeof(name);++i) if (name[i]) return false;
        return true;
    }
};

// The serialized owner must hold both ports and the exact writable
// envelope until this function returns. Registration creates a DOWN port,
// never an airtime grant. A failed finish must not discard an older port.
template<class Owner>
IOReturn createPeer(Owner &owner,apple80211_virt_if_create_data *data) {
    using Request=apple80211_virt_if_create_data;
    if (!data || !owner.writable(data,sizeof(Request))) return kIOReturnBadArgument;
    Request original{};
    __builtin_memcpy(&original,data,sizeof(original));
    if (original.role!=APPLE80211_VIF_AWDL) return kIOReturnUnsupported;
    const uint8_t zero[16]={};
    if (original.version!=1 || original.unk1 ||
        __builtin_memcmp(original.bsd_name,zero,sizeof(zero))) return kIOReturnBadArgument;

    orchard_peer_registration before{},after{};
    if (!owner.snapshot(before) || !orchard_registration_valid(&before) ||
        __builtin_memcmp(original.mac,before.local[1],6)) return kIOReturnNotReady;
    typename Owner::Hold hold{};
    if (!owner.acquire(before,hold)) return kIOReturnNotReady;
    PeerPortReport port{};
    // Review can call back into the host. Revalidate the original envelope
    // afterwards; commit and the output copy must not call out again.
    bool ok=owner.inspect(hold,port) && port.matches(before) &&
        owner.snapshot(after) && orchard_registration_same(&before,&after) &&
        owner.review(hold,after) &&
        owner.writable(data,sizeof(Request)) && !__builtin_memcmp(data,&original,sizeof(original));
    if (!ok || !owner.commit(hold)) {
        owner.cancel(hold);
        return kIOReturnNotReady;
    }
    // Only the BSD-assigned name goes back. Never invent a name or
    // return success simply because registerService was called.
    __builtin_memcpy(data->bsd_name,port.name,sizeof(port.name));
    return kIOReturnSuccess;
}
}
