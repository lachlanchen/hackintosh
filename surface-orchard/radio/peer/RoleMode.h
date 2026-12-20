// SPDX-License-Identifier: GPL-2.0-only
#pragma once
/* Neither survey target can exchange peer data or publish a peer interface.
 * Require an explicit paired build on both sides of the MLAN boundary. */
#if defined(ORCHARD_LOCAL_ROLE) && (!defined(ORCHARD_ROLE_SURVEY) || (defined(KERNEL) && !defined(ORCHARD_DOCK_ROLE)))
#error "A kernel local role needs the dedicated Dock build"
#endif
#if defined(ORCHARD_DOCK_ROLE) && !defined(ORCHARD_LOCAL_ROLE)
#error "Incomplete local role target"
#endif
#if defined(ORCHARD_ROLE_SURVEY)
#if !defined(WIFI_DIRECT_SUPPORT) || defined(ORCHARD_PEER_FIXTURE) || \
    defined(ORCHARD_SINGLE_STATION) || defined(ORCHARD_HOST_MAILBOX) || \
    !defined(PCIE8897) || !defined(PCIE) || !defined(MLAN_64BIT)
#error "Role survey requires the isolated 8897 dual-role target"
#endif
#elif defined(ORCHARD_PEER_DEVICE)
#include "PeerTarget.h"
#elif !defined(ORCHARD_PEER_FIXTURE)
#error "Not a dual-role target"
#endif
