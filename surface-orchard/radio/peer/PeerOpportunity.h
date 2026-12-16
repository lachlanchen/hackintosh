// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerRequest.h"
#include "PeerObservation.h"

/* A synchronized owner must supply this budget. It is not inferred from
 * beacon timing or from a successful remain-on-channel command. */
typedef struct {
    t_u64 start_ns, end_ns, worst_ns, association;
    t_u8 bssid[6], channel;
} orchard_home_slot;

typedef struct {
    orchard_peer_binding peer;
    orchard_home_slot slot;
    t_u8 master[6];
} orchard_aw_grant;

#ifdef ORCHARD_HOST_MAILBOX
typedef struct {
    t_u32 phase;
    orchard_aw_grant grant;
} orchard_prediction_slot;
#endif

/* No raw Apple IOCTL pointers outlive the setter. An incomplete profile
 * never supplies a TX/RX window. */
typedef struct {
    orchard_peer_binding binding;
    t_u16 period;
    t_u8 seen, master[6], mode, channel;
} orchard_aw_control;

/* A serialized owner must independently bound one local AW on the same
 * continuous clock as the remote projection. Use the latest opening and
 * earliest closing, including clock error and guards. Never substitute a
 * remote counter, a callback timestamp or the time a command was queued. */
typedef struct {
    orchard_peer_binding binding;
    t_u64 revision, policy, open_ns, close_ns;
    t_u16 counter;
    t_u8 country[2];
} orchard_local_aw;

/* Owned by the experimental adapter, not borrowed from an IOCTL, packet,
 * or interface that may disappear while a packet is waiting. Serialized
 * by the same owner as MLAN queueing and station state transitions. */
typedef struct {
    t_u64 latest, policy;
    orchard_aw_control control;
    orchard_aw_grant remote;
    orchard_local_aw local;
    t_u8 request[OrchardSequenceBytes];
#ifdef ORCHARD_HOST_MAILBOX
    /* The queues share only cancellation and readiness markers here. */
    t_u32 *publication_state;
    t_u32 *change_phase;
    orchard_prediction_slot *prediction;
#endif
} orchard_aw_state;

#ifdef ORCHARD_HOST_MAILBOX
enum {
    OrchardPredictOff, OrchardPredictOwned, OrchardPredictListening,
    OrchardPredictReceived, OrchardPredictMeasured, OrchardPredictReading, OrchardPredictWaiting,
    OrchardPredictArmed, OrchardPredictRetired, OrchardPredictDelivering,
    OrchardPredictOpening, OrchardPredictClosing,
    OrchardPredictQueued, OrchardPredictLatched, OrchardPredictLead, OrchardPredictTrail
};
enum { OrchardChangeUnbound, OrchardChangeIdle, OrchardChangeQueued,
       OrchardChangeApplied, OrchardChangeCancelled };
static inline void orchard_aw_withdraw(orchard_aw_state *s)
{
    t_u32 *word=__atomic_load_n(&s->publication_state,__ATOMIC_ACQUIRE);
    if (word) __atomic_store_n(word,0,__ATOMIC_RELEASE);
}
#endif

static inline int orchard_aw_settled(const orchard_aw_state *s)
{
#ifdef ORCHARD_HOST_MAILBOX
    const orchard_prediction_slot *slot=__atomic_load_n(&s->prediction,__ATOMIC_ACQUIRE);
    if (slot && __atomic_load_n(&slot->phase,__ATOMIC_ACQUIRE)!=OrchardPredictArmed) return 0;
    t_u32 *phase=__atomic_load_n(&s->change_phase,__ATOMIC_ACQUIRE);
    return !phase || __atomic_load_n(phase,__ATOMIC_ACQUIRE)==OrchardChangeIdle;
#else
    (void)s;
    return 1;
#endif
}

static inline void orchard_aw_retire_slot(orchard_aw_state *state)
{
#ifdef ORCHARD_HOST_MAILBOX
    orchard_aw_withdraw(state);
#endif
    __builtin_memset(&state->remote,0,sizeof(state->remote));
    __builtin_memset(&state->local,0,sizeof(state->local));
}

static inline void orchard_aw_revoke(orchard_aw_state *state)
{
    /* Keep both high-water marks across disconnect and same-address rebind. */
    orchard_aw_retire_slot(state);
    __builtin_memset(&state->control,0,sizeof(state->control));
    __builtin_memset(state->request,0,sizeof(state->request));
}

static inline void orchard_aw_disconnected(orchard_aw_state *s)
{
#ifdef ORCHARD_HOST_MAILBOX
    orchard_prediction_slot *slot=__atomic_load_n(&s->prediction,__ATOMIC_ACQUIRE);
    if (slot) __atomic_store_n(&slot->phase,OrchardPredictRetired,__ATOMIC_RELEASE);
    t_u32 *phase=__atomic_load_n(&s->change_phase,__ATOMIC_ACQUIRE);
    if (phase) __atomic_store_n(phase,OrchardChangeCancelled,__ATOMIC_RELEASE);
#endif
    orchard_aw_revoke(s);
}
