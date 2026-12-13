// SPDX-License-Identifier: GPL-2.0-only
#pragma once

typedef struct {
    t_u64 epoch[2], association;
    t_u8 local[6], remote[6], channel;
} orchard_peer_binding;

/* A synchronized owner must supply this budget. It is not inferred from
 * beacon timing or from a successful remain-on-channel command. */
typedef struct {
    t_u64 start_ns, end_ns, worst_ns, association;
    t_u8 bssid[6], channel;
} orchard_home_slot;

typedef struct {
    orchard_peer_binding peer;
    orchard_home_slot slot;
} orchard_aw_grant;

/* A serialized owner must independently bound one local AW on the same
 * continuous clock as the remote projection. Use the latest opening and
 * earliest closing, including clock error and guards. Never substitute a
 * remote counter, a callback timestamp or the time a command was queued. */
typedef struct {
    orchard_peer_binding binding;
    t_u64 revision, open_ns, close_ns;
    t_u16 counter;
    t_u8 country[2];
} orchard_local_aw;

/* Owned by the experimental adapter, not borrowed from an IOCTL, packet,
 * or interface that may disappear while a packet is waiting. Serialized
 * by the same owner as MLAN queueing and station state transitions. */
typedef struct {
    t_u64 latest;
    orchard_aw_grant remote;
    orchard_local_aw local;
    t_u8 request[400];
} orchard_aw_state;

static inline void orchard_aw_revoke(orchard_aw_state *state)
{
    /* Keep the high-water mark across disconnect and same-address rebind. */
    const t_u64 latest=state->latest;
    __builtin_memset(state,0,sizeof(*state));
    state->latest=latest;
}
