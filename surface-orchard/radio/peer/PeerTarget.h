// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#if defined(ORCHARD_PEER_ADMISSION) && (!defined(ORCHARD_PEER_RFC1042) || !defined(ORCHARD_PEER_WAKE) || !defined(ORCHARD_PEER_STEADY))
#error "The first-turn gate requires the independent attended station"
#endif
#if defined(ORCHARD_PEER_RFC1042) && !defined(ORCHARD_TX_RECEIPT)
#error "The separate receive envelope requires the reviewed TX receipt build"
#endif
#if defined(ORCHARD_TX_RECEIPT) && !defined(ORCHARD_PEER_BURST)
#error "TX receipts require the bounded second frame"
#endif
#if defined(ORCHARD_TX_RECEIPT_TURNS) && !defined(ORCHARD_TX_RECEIPT)
#error "Extra main turns cannot replace the original PCIe receipt"
#endif
#if defined(ORCHARD_PEER_BURST) && !defined(ORCHARD_PEER_PASS)
#error "A second frame requires a confirmed consecutive completion"
#endif
#if defined(ORCHARD_PEER_PASS) && !defined(ORCHARD_PEER_REPLY)
#error "TX completion handoff requires the guarded reply path"
#endif
#if defined(ORCHARD_PEER_REPLY) && !defined(ORCHARD_PEER_FULL_RX)
#error "Reply handoff requires the reviewed full receive path"
#endif
#if defined(ORCHARD_PEER_FULL_RX) && !defined(ORCHARD_PEER_EARLY_MAC)
#error "The extended receive buffer is limited to the isolated early-address build"
#endif
#if defined(ORCHARD_PEER_EARLY_MAC) && (!defined(ORCHARD_PEER_CHILD_ID) || !defined(ORCHARD_PEER_JOIN) || \
    !defined(ORCHARD_PEER_STANDBY))
#error "Early address assignment requires the reviewed Join and child-identity paths"
#endif
#if defined(ORCHARD_PEER_CHILD_ID) && !defined(ORCHARD_PEER_TX_YIELD)
#error "Child identity requires the reviewed guarded TX path"
#endif
#if defined(ORCHARD_PEER_TX_YIELD) && !defined(ORCHARD_PEER_BIND_GUARD)
#error "A deferred output requires the guarded desktop binding"
#endif
#if defined(ORCHARD_PEER_BIND_GUARD) && !defined(ORCHARD_PEER_RELAY)
#error "Final child verification requires deferred BSD binding"
#endif
#if defined(ORCHARD_PEER_RELAY) && !defined(ORCHARD_PEER_STEADY)
#error "Deferred BSD binding requires staged publication"
#endif
// Host-only tests and the private 24G720 adapter share a protocol core,
// never their admission rules. A plain station has neither target.
#ifdef ORCHARD_PEER_CORE
#error "Select a peer target, not the core directly"
#endif
#if defined(ORCHARD_PEER_DEVICE)
#if defined(ORCHARD_PEER_FIXTURE) || defined(ORCHARD_SINGLE_STATION) || \
    defined(ORCHARD_ROLE_SURVEY) || defined(ORCHARD_LOCAL_ROLE) || \
    defined(ORCHARD_DOCK_ROLE) || defined(ORCHARD_SCRATCH_TEST) || defined(ORCHARD_SLOT_REHEARSAL) || \
    !defined(KERNEL) || !defined(__x86_64__) || !defined(ORCHARD_PEER_FUSION) || \
    !defined(ORCHARD_HOST_MAILBOX) || !defined(WIFI_DIRECT_SUPPORT) || \
    !defined(ORCHARD_PAIRED_ANTENNA) || !defined(ORCHARD_REGION_REVIEW) || \
    !defined(ORCHARD_STATION_DEFAULTS) || !defined(ORCHARD_DOMAIN_LEASE)
#error "A device peer needs the reviewed paired, mapped x86 kernel build"
#endif
#define ORCHARD_PEER_CORE 1
#elif defined(ORCHARD_PEER_FIXTURE)
#define ORCHARD_PEER_CORE 1
#endif
