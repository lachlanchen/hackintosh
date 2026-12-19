// SPDX-License-Identifier: GPL-2.0-only
#pragma once
/* Neither target can exchange peer data or publish a peer interface.
 * Only the separate local-address fixture may issue a secondary SET. */
#if defined(ORCHARD_LOCAL_ROLE) && (!defined(ORCHARD_ROLE_SURVEY) || defined(KERNEL))
#error "Local role assignment is restricted to the isolated host test"
#endif
#if defined(ORCHARD_ROLE_SURVEY)
#if !defined(WIFI_DIRECT_SUPPORT) || defined(ORCHARD_PEER_FIXTURE) || \
    defined(ORCHARD_SINGLE_STATION) || defined(ORCHARD_HOST_MAILBOX) || \
    !defined(PCIE8897) || !defined(PCIE) || !defined(MLAN_64BIT)
#error "Role survey requires the isolated 8897 dual-role target"
#endif
#elif !defined(ORCHARD_PEER_FIXTURE)
#error "Not a dual-role target"
#endif
