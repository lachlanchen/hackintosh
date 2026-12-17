// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerOpportunity.h"
#include "PeerBoundary.h"
#include "PeerClockStorage.h"

/* A synchronized LOCAL scheduler reads its unwrapped AW ordinal twice
 * around each new station GET_TSF. It must retire generation on sleep,
 * reset or loss of sync. Never use a received frame or the AP clock as
 * this source. A caller without a live local source cannot start. */
typedef struct {
    orchard_peer_binding binding;
    t_u64 generation,policy,ordinal;
    t_u8 master[6];
} orchard_local_tick;

typedef struct {
    const orchard_aw_grant *target;
    orchard_aw_grant saved;
    orchard_clock_pair *pair;
    orchard_clock_sample reference;
    orchard_local_tick initial;
    orchard_boundary boundary;
    t_u64 latest,stamp,stamp_before;
    t_u64 first_us,first_start,first_end;
    t_ptr token;
    t_u32 ppm,guard,marks,inside_main;
    t_u8 country[2];
} orchard_local_phase;

/* Wired by an in-kernel scheduler before publication or left zeroed.
 * Context, reader and command buffers live until the two workers drain.
 * The reader must sample synchronously, cannot sleep or call into MLAN
 * and is never supplied through a packet, Apple request or user client. */
typedef struct {
    int (*read_local)(void *,orchard_local_tick *);
    void *context;
    orchard_local_phase proof;
    orchard_clock_pair clocks;
    t_u32 retired;
} orchard_phase_io;
