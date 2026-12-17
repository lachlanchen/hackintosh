// SPDX-License-Identifier: GPL-2.0-only
#pragma once

/* mlan_main.h includes this before NXP defines its own integer limits.
 * Importing stdint.h here changes the arithmetic in unrelated C units. */
typedef __UINT64_TYPE__ orchard_stamp_word;
typedef __UINT32_TYPE__ orchard_stamp_count;

typedef struct {
    orchard_stamp_word epoch[2], association;
    unsigned char local[6], remote[6], channel;
} orchard_peer_binding;

/* Both points must be independent device measurements, not callback,
 * dequeue, interrupt or sender timestamps. A narrow counter requires
 * a measured period and reset generation. Never exported as an IOCTL. */
typedef struct {
    orchard_peer_binding binding;
    orchard_stamp_word device_ns, first_us, last_us;
    orchard_stamp_word period_ns, clock_generation;
} orchard_rx_latch;

/* The controller supplies the two published interface IDs; probe is the
 * renewal token, not the original registration. No borrowed addresses. */
typedef struct {
    orchard_stamp_word station,peer,probe;
    orchard_peer_binding binding;
    orchard_stamp_word worst_ns;
    orchard_stamp_count ppm;
} orchard_observation;

/* A software schedule from the local controller, valid for one short
 * lease. edge_ns is the start of ordinal on the continuous local clock,
 * not a remote countdown, station TSF or packet receive timestamp. */
typedef struct {
    orchard_peer_binding binding;
    orchard_stamp_word station,peer,probe,generation;
    orchard_stamp_word ordinal,edge_ns,expires_ns;
    unsigned char master[6];
    unsigned char watch_group; /* Observe only. Consume the local slot before its first use. */
} orchard_local_schedule;

typedef struct {
    orchard_stamp_word station,peer,probe;
    orchard_stamp_count window;
    orchard_rx_latch left,right;
} orchard_confirmation;

// Only from a trusted local clock source, never the frame being dated.
// Copy just the 12 timestamp bytes, not a descriptor or an address.
typedef struct {
    orchard_peer_binding binding;
    orchard_stamp_word serial,generation,era_ns,before_ns,after_ns;
    unsigned char timestamp[12];
} orchard_timed_receipt;

typedef struct {
    orchard_stamp_word station,peer,probe;
    orchard_stamp_count window;
    orchard_timed_receipt events[2];
} orchard_station_receipts;

static inline int orchard_aw_same_peer(const orchard_peer_binding *a,const orchard_peer_binding *b)
{
    return a->association==b->association && a->channel==b->channel &&
        a->epoch[0]==b->epoch[0] && a->epoch[1]==b->epoch[1] &&
        !__builtin_memcmp(a->local,b->local,6) && !__builtin_memcmp(a->remote,b->remote,6);
}
