// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdint.h>
#include "PeerCall.hpp"

// A synchronous, serialized IO80211 owner must attest the exact envelope.
// A typed pointer by itself is not a length. Do not use sizeof an SDK
// fallback record: two of the 24G720 records are larger than those types.
// Never store the caller's pointer or submit a partially filled record.
template<class Family, class Owner>
class OrchardPeerSetters : public Family {
    IOReturn accept(orchard_sync_key key, const void *source) {
        auto &owner = *static_cast<Owner *>(this);
#ifdef ORCHARD_PEER_INTENT
        // A refused idle request is not a change to a live agreement.
        // Invalidating a still unbound peer closes its future TX queues.
        if (!owner.queue || !owner.queue->inGate() || !owner.binding.adapter)
            return kIOReturnNotReady;
#endif
        orchard_sync_request request{};
        OrchardPeerCall::Receipt proof;
        request.key = key;
        const auto size = orchard_sync_size(key);
        if (source && size && size <= sizeof(request.bytes) &&
            owner.matchesEnvelope(key,source,size,proof) && proof.ticket()) {
            __builtin_memcpy(request.bytes, source, orchard_sync_active(key));
            request.count = size;
        }
        // An invalid update must also withdraw any previous agreement.
        return owner.commitSync(request,proof);
    }
public:
    using Family::Family;
    IOReturn setAWDL_SYNC_ENABLED(apple80211_awdl_sync_enabled *p) override {
#ifdef ORCHARD_PEER_SETUP
        auto &owner=*static_cast<Owner *>(this);
        if (owner.namedIdle(117)) return owner.setupActivation(p);
#ifdef ORCHARD_PEER_FOLLOW
        if (owner.directFollower()) return owner.followerEnable(p,true);
#endif
#endif
        return accept(OrchardSyncEnable, p);
    }
    IOReturn setAWDL_SYNC_PARAMS(apple80211_awdl_sync_params *p) override {
#ifdef ORCHARD_PEER_SETUP
        auto &owner=*static_cast<Owner *>(this);
        if (owner.namedIdle(116)) return owner.setPreference(116,p);
#endif
        return accept(OrchardSyncParams, p);
    }
    IOReturn setAWDL_SYNC_STATE(apple80211_awdl_sync_state *p) override {
#ifdef ORCHARD_PEER_SETUP
        auto &owner=*static_cast<Owner *>(this);
        if (owner.namedIdle(134)) return owner.setupState(p);
#endif
        return accept(OrchardSyncState, p);
    }
    IOReturn setAWDL_PRESENCE_MODE(apple80211_awdl_presence_mode *p) override {
#ifdef ORCHARD_PEER_SETUP
        auto &owner=*static_cast<Owner *>(this);
        if (owner.namedIdle(136)) return owner.setPreference(136,p);
#endif
        return accept(OrchardSyncPresence, p);
    }
    IOReturn setAWDL_MASTER_CHANNEL(apple80211_awdl_master_channel *p) override {
#ifdef ORCHARD_PEER_SETUP
        auto &owner=*static_cast<Owner *>(this);
        if (owner.namedIdle(132)) return owner.setPreference(132,p);
#endif
        return accept(OrchardSyncChannel, p);
    }
    IOReturn setAWDL_SYNCHRONIZATION_CHANNEL_SEQUENCE(apple80211_awdl_sync_channel_sequence *p) override {
#ifdef ORCHARD_PEER_SETUP
        auto &owner=*static_cast<Owner *>(this);
        if (owner.namedIdle(129)) return owner.setupSlots(p);
#endif
        return accept(OrchardSyncSequence, p);
    }
};
