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
        return accept(OrchardSyncEnable, p);
    }
    IOReturn setAWDL_SYNC_PARAMS(apple80211_awdl_sync_params *p) override {
        return accept(OrchardSyncParams, p);
    }
    IOReturn setAWDL_SYNC_STATE(apple80211_awdl_sync_state *p) override {
        return accept(OrchardSyncState, p);
    }
    IOReturn setAWDL_PRESENCE_MODE(apple80211_awdl_presence_mode *p) override {
        return accept(OrchardSyncPresence, p);
    }
    IOReturn setAWDL_MASTER_CHANNEL(apple80211_awdl_master_channel *p) override {
        return accept(OrchardSyncChannel, p);
    }
    IOReturn setAWDL_SYNCHRONIZATION_CHANNEL_SEQUENCE(apple80211_awdl_sync_channel_sequence *p) override {
        return accept(OrchardSyncSequence, p);
    }
};
