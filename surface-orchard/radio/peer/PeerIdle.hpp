// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#if !defined(ORCHARD_PEER_DEMAND) || !defined(ORCHARD_PEER_IDLE_QUERY)
#error "Idle replies belong only to the reviewed inactive peer"
#endif

// The only direct reply is the complete, pointer-free 24G720 record
// for GET 117. The station, not a caller's version field or pointer,
// vouches for the original, named, still DOWN port on the Apple gate.
static_assert(APPLE80211_VERSION==1 && sizeof(apple80211_awdl_sync_enabled)==12 &&
    __builtin_offsetof(apple80211_awdl_sync_enabled,version)==0 &&
    __builtin_offsetof(apple80211_awdl_sync_enabled,enabled)==8);

template <class Check>
static inline bool orchardIdleReply(apple80211_awdl_sync_enabled *output,Check namedDown) {
    if (!output || !namedDown()) return false;
    apple80211_awdl_sync_enabled reply{};
    reply.version=APPLE80211_VERSION;
    *output=reply;
    return true;
}
