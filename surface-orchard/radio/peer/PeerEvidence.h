// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerOpportunity.h"

/* Value types shared by the C receive worker and nonmoving probe.
 * No pointer into a recycled descriptor or firmware packet survives. */
typedef struct {
    t_u16 counter, remaining;
    t_u8 master[6], guard, sequence[32];
    t_u16 home;
} orchard_aw_timing;

typedef struct {
    orchard_aw_timing timing;
    orchard_peer_binding binding;
    t_u64 early, late, confirmed;
} orchard_aw_observation;

typedef struct {
    /* Zero period means absolute. For a narrow counter the lower edge is
     * in (0,period] and the upper edge may extend into the following turn. */
    t_u64 early_ns, late_ns, period_ns;
} orchard_rx_stamp;

typedef struct {
    orchard_rx_stamp stamp;
    orchard_aw_timing timing;
    orchard_peer_binding binding;
    t_u8 station[6], ap[6], country[COUNTRY_CODE_LEN];
} orchard_aw_pending;
