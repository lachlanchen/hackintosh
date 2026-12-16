// SPDX-License-Identifier: GPL-2.0-only
#pragma once
/* The readback experiment has no peer data, scheduling, assignment or
 * publication path. Do not combine it with the simulated peer controller. */
#if defined(ORCHARD_ROLE_SURVEY)
#if !defined(WIFI_DIRECT_SUPPORT) || defined(ORCHARD_PEER_FIXTURE) || \
    defined(ORCHARD_SINGLE_STATION) || defined(ORCHARD_HOST_MAILBOX) || \
    !defined(PCIE8897) || !defined(PCIE) || !defined(MLAN_64BIT)
#error "Role survey requires the isolated 8897 dual-role target"
#endif
#elif !defined(ORCHARD_PEER_FIXTURE)
#error "Not a dual-role target"
#endif
