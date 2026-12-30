// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerSetters.hpp"
#include <stdint.h>
#ifdef ORCHARD_PEER_IDLE_QUERY
#include "PeerIdle.hpp"
#endif

// Require an independent writable envelope for this synchronous call.
// Nothing is written on a stale request, including its version field.
template<class Family, class Owner>
class OrchardPeerTiming : public OrchardPeerSetters<Family,Owner> {
    IOReturn answer(orchard_sync_key key, void *destination) {
        auto &owner=*static_cast<Owner *>(this);
        const auto n=orchard_sync_size(key);
        orchard_sync_request response{};
        OrchardPeerCall::Receipt proof;
        uint64_t serial=0;
        if (!destination || !n || n>sizeof(response.bytes) ||
            !owner.matchesOutput(key,destination,n,proof)) return kIOReturnBadArgument;
        if (!owner.readSync(key,serial,&response) || !serial || response.key!=key || response.count!=n ||
            !owner.matchesOutput(key,destination,n,proof))
            return kIOReturnNotReady;
        // The final worker check can revoke or replace the original call.
        // Its ticket is in/out; changing it is not confirmation.
        const auto expected=serial;
        if (!owner.readSync(key,serial,nullptr) || serial!=expected || !proof.consume())
            return kIOReturnNotReady;
        __builtin_memcpy(destination,response.bytes,n);
        return kIOReturnSuccess;
    }
public:
    using OrchardPeerSetters<Family,Owner>::OrchardPeerSetters;
    IOReturn getAWDL_SYNC_ENABLED(apple80211_awdl_sync_enabled *p) override {
#ifdef ORCHARD_PEER_IDLE_QUERY
        if (orchardIdleReply(p,[this] { return static_cast<Owner *>(this)->namedIdle(); }))
            return kIOReturnSuccess;
#ifdef ORCHARD_PEER_FOLLOW
        auto &owner=*static_cast<Owner *>(this);
        if (owner.directFollower()) return owner.followerEnable(p,false);
#endif
#endif
        return answer(OrchardSyncEnable,p);
    }
    IOReturn getAWDL_SYNC_PARAMS(apple80211_awdl_sync_params *p) override {
#ifdef ORCHARD_PEER_SETUP
        auto &owner=*static_cast<Owner *>(this);
        if (owner.namedIdle(116)) return owner.getPreference(116,p);
#endif
        return answer(OrchardSyncParams,p);
    }
    IOReturn getAWDL_SYNC_STATE(apple80211_awdl_sync_state *p) override {
        return answer(OrchardSyncState,p);
    }
    IOReturn getAWDL_PRESENCE_MODE(apple80211_awdl_presence_mode *p) override {
#ifdef ORCHARD_PEER_SETUP
        auto &owner=*static_cast<Owner *>(this);
        if (owner.namedIdle(136)) return owner.getPreference(136,p);
#endif
        return answer(OrchardSyncPresence,p);
    }
    IOReturn getAWDL_MASTER_CHANNEL(apple80211_awdl_master_channel *p) override {
#ifdef ORCHARD_PEER_SETUP
        auto &owner=*static_cast<Owner *>(this);
        if (owner.namedIdle(132)) return owner.getPreference(132,p);
#endif
        return answer(OrchardSyncChannel,p);
    }
    IOReturn getAWDL_SYNCHRONIZATION_CHANNEL_SEQUENCE(apple80211_awdl_sync_channel_sequence *p) override {
#ifdef ORCHARD_PEER_SETUP
        auto &owner=*static_cast<Owner *>(this);
        if (owner.namedIdle(129)) return owner.getPreference(129,p);
#endif
        return answer(OrchardSyncSequence,p);
    }
};
