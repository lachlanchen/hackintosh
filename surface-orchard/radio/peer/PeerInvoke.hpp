// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerRequest.h"

// IO80211 passes typed pointers, but the checked dispatch span, not the
// size of a fallback SDK declaration, defines each record on this build.
template<class Protocol>
IOReturn orchard_peer_invoke(Protocol &p,orchard_sync_key key,void *data,bool write)
{
    // Even a null SET must reach the typed rejection path so that it
    // withdraws an earlier agreement. Neither method reads it as data.
    switch (key) {
    case OrchardSyncEnable: {
        auto arg=static_cast<apple80211_awdl_sync_enabled *>(data);
        return write ? p.setAWDL_SYNC_ENABLED(arg) : p.getAWDL_SYNC_ENABLED(arg);
    }
    case OrchardSyncParams: {
        auto arg=static_cast<apple80211_awdl_sync_params *>(data);
        return write ? p.setAWDL_SYNC_PARAMS(arg) : p.getAWDL_SYNC_PARAMS(arg);
    }
    case OrchardSyncState: {
        auto arg=static_cast<apple80211_awdl_sync_state *>(data);
        return write ? p.setAWDL_SYNC_STATE(arg) : p.getAWDL_SYNC_STATE(arg);
    }
    case OrchardSyncPresence: {
        auto arg=static_cast<apple80211_awdl_presence_mode *>(data);
        return write ? p.setAWDL_PRESENCE_MODE(arg) : p.getAWDL_PRESENCE_MODE(arg);
    }
    case OrchardSyncChannel: {
        auto arg=static_cast<apple80211_awdl_master_channel *>(data);
        return write ? p.setAWDL_MASTER_CHANNEL(arg) : p.getAWDL_MASTER_CHANNEL(arg);
    }
    case OrchardSyncSequence: {
        auto arg=static_cast<apple80211_awdl_sync_channel_sequence *>(data);
        return write ? p.setAWDL_SYNCHRONIZATION_CHANNEL_SEQUENCE(arg)
                     : p.getAWDL_SYNCHRONIZATION_CHANNEL_SEQUENCE(arg);
    }
    default: return kIOReturnBadArgument;
    }
}
