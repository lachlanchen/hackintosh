// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerTarget.h"
#if defined(ORCHARD_PEER_WAKE) && !defined(ORCHARD_PEER_CHILD_ID)
#error "Station wake needs the guarded desktop build with child identity"
#endif
#if defined(ORCHARD_PEER_LATE) && (!defined(ORCHARD_PEER_START) || !defined(ORCHARD_CHANNEL_MAP) || !defined(ORCHARD_PEER_POLICY))
#error "Deferred discovery requires the mapped, policy-aware peer owner"
#endif
#ifndef ORCHARD_PEER_CORE
#error "Not part of the daily station"
#endif
#ifdef KERNEL
#include <IOKit/IOLocks.h>
#include <kern/clock.h>
#include <kern/thread_call.h>
#endif

// Unpublished IOService client. Never open the provider: didTerminate
// must be able to hold its stop until the last BSD detach completes.
class OrchardPeerPump final : public IOService {
    OSDeclareDefaultStructors(OrchardPeerPump)
    using Host=MarvellW8897MlanHost::Context;
    using Advance=OrchardPeerOwner::Advance;
public:
    static OrchardPeerPump *install(MarvellW8897Controller *);
    bool arm(MarvellW8897Controller *,Host *,uint64_t);
#ifdef ORCHARD_PEER_STANDBY
    bool prime(MarvellW8897Controller *,Host *);
#ifdef ORCHARD_PEER_LATE
    uint64_t pendingStart() const;
    void abandonStart(uint64_t);
#ifdef ORCHARD_PEER_WAKE
    void stationWorker(thread_call_t,bool);
#endif
#endif
#endif
    bool measured(MarvellW8897Controller *,Host *,uint64_t);
#ifdef ORCHARD_PEER_TURNS
    bool pulse(MarvellW8897Controller *,Host *,uint64_t,unsigned);
#endif
#ifdef ORCHARD_PEER_POLICY
    IOReturn setProperties(OSObject *) override;
    uint64_t takePolicy();
#endif
    bool requestTerminate(IOService *,IOOptionBits) override;
    bool terminate(IOOptionBits) override;
    bool willTerminate(IOService *,IOOptionBits) override;
    bool didTerminate(IOService *,IOOptionBits,bool *) override;
    void free() override;
private:
    static void fired(thread_call_param_t,thread_call_param_t);
    void turn();
    void reportCreation();
    void closeLocked();
    void finish();
    IOLock *lock=nullptr;
    thread_call_t call=nullptr;
    // An event may bring an existing deadline forward, but cannot
    // create an extra callback during teardown.
    enum class Phase { fresh, active, finished };
    Phase phase=Phase::fresh;
    bool closing=false,providerEnding=false,deferred=false;
    bool urgent=false,issued=false;
    IOOptionBits options=0;
    MarvellW8897Controller *controller=nullptr;
    Host *context=nullptr;
    uint64_t token=0;
#ifdef ORCHARD_PEER_STANDBY
    uint64_t pendingJoin=0;
    bool schedule(MarvellW8897Controller *,Host *,uint64_t);
#endif
    unsigned interval=0;
#ifdef ORCHARD_PEER_TURNS
    unsigned collisions=0;
    unsigned notified=0;
    bool sooner=false;
#endif
    uint32_t reported=UINT32_MAX;
#ifdef ORCHARD_PEER_START
    uint32_t reportedStart=0;
#endif
#ifdef ORCHARD_PEER_RELAY
    uint32_t reportedBind=0;
#endif
#ifdef ORCHARD_PEER_SETUP
    uint32_t reportedSetup=0;
#endif
#ifdef ORCHARD_PEER_POLICY
    uint64_t policyStamp=0;
#ifdef ORCHARD_PEER_LATE
    uint64_t startStamp=0;
#ifdef ORCHARD_PEER_WAKE
#ifdef ORCHARD_PEER_ADMISSION
    OrchardPeerEntry entry;
#endif
    thread_call_t stationCall=nullptr;
    bool retired=false;
#endif
    bool claimStartLocked();
#endif
#endif
#ifdef ORCHARD_PEER_DEVICE
    uint32_t homeStatus=0,homeTurns=0;
#ifdef ORCHARD_PEER_FOLLOW
    uint32_t followEvidence=0;
#endif
#ifdef ORCHARD_HOME_RECEIPTS
    uint32_t homeEvidence=0;
#endif
#endif
    Advance last=Advance::rejected;
};
