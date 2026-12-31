// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerOpportunity.h"
#include "ReceiptStamp.h"

/* Independent local event witnessed in both clock domains. The owner must
 * prove that the same device clock stamps both roles, including continuity
 * of the counter era. The host bracket starts BEFORE the event can occur,
 * not when its buffer is dequeued. Never populate this from the AWDL
 * message being dated, a peer clock or an assumed firmware latency. */
typedef struct {
    orchard_peer_binding binding;
    t_u64 serial,generation,era_ns;
    t_u64 before_ns,after_ns;
    orchard_rx_stamp stamp;
} orchard_cross_event;

#ifdef ORCHARD_PEER_EMBEDDED
enum { OrchardAwExternal=0, OrchardAwEmbedded=1, OrchardAwSimple=2 };
#endif

/* Value types shared by the C receive worker and nonmoving probe.
 * No pointer into a recycled descriptor or firmware packet survives. */
typedef struct {
    t_u16 counter, remaining;
    t_u8 master[6], guard, sequence[32], primary_rate, root_claim;
#ifdef ORCHARD_PEER_EMBEDDED
    t_u8 form;
#endif
    t_u16 home;
} orchard_aw_timing;

typedef struct {
    orchard_aw_timing timing;
    orchard_peer_binding binding;
    t_u64 early, late, confirmed;
} orchard_aw_observation;

typedef struct {
    orchard_rx_stamp stamp;
    orchard_aw_timing timing;
    orchard_peer_binding binding;
    t_u8 station[6], ap[6], country[COUNTRY_CODE_LEN];
} orchard_aw_pending;
