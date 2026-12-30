// SPDX-License-Identifier: GPL-2.0-only
#include "PeerPump.hpp"
OSDefineMetaClassAndStructors(OrchardPeerPump,IOService)
#ifdef ORCHARD_PEER_POLICY
#include "PeerPolicyPump.inc"
#endif

OrchardPeerPump *OrchardPeerPump::install(MarvellW8897Controller *c) {
    if (!c || c->isInactive()) return nullptr;
    auto *p=new OrchardPeerPump;
    if (!p) return nullptr;
    if (p->init() && (p->lock=IOLockAlloc()) &&
        (p->call=thread_call_allocate_with_options(fired,p,THREAD_CALL_PRIORITY_KERNEL,
                                                    THREAD_CALL_OPTIONS_ONCE)) && p->attach(c)) {
#ifdef ORCHARD_PEER_ADMISSION
        if (p->entry.install(c,c->getWorkQueue()) && p->start(c)) return p;
#else
        if (p->start(c)) return p;
#endif
        p->detach(c);
    }
    p->release();
    return nullptr;
}

bool OrchardPeerPump::arm(MarvellW8897Controller *c,Host *h,uint64_t generation) {
#ifdef ORCHARD_PEER_STANDBY
    return generation && schedule(c,h,generation);
}

bool OrchardPeerPump::prime(MarvellW8897Controller *c,Host *h) {
    return schedule(c,h,0);
}

bool OrchardPeerPump::schedule(MarvellW8897Controller *c,Host *h,uint64_t generation) {
    if (!c || !h || generation>UINT32_MAX || isInactive() ||
#else
    if (!c || !h || !generation || generation>UINT32_MAX || isInactive() ||
#endif
        c->isInactive() || c!=getProvider() || c->isCommandProhibited(0)) return false;
    IOLockLock(lock);
#ifdef ORCHARD_PEER_STANDBY
    if (!closing && generation && phase==Phase::active && !token && !pendingJoin &&
        controller==c && context==h) {
        // Do not replace the token being used by an outstanding call.
        pendingJoin=generation;
        sooner=true;
        if (thread_call_cancel(call)) thread_call_enter(call);
        IOLockUnlock(lock);
        return true;
    }
#endif
    const bool startNow=!closing && phase==Phase::fresh
#ifdef ORCHARD_PEER_LATE
        && !providerEnding && !deferred && claimStartLocked()
#endif
        ;
    if (startNow) {
        phase=Phase::active;
        controller=c;
        context=h;
        token=generation;
        retain();
        c->retain();
    }
    IOLockUnlock(lock);
    if (startNow) thread_call_enter(call);
    return startNow;
}

bool OrchardPeerPump::measured(MarvellW8897Controller *c,Host *h,uint64_t generation) {
#ifdef ORCHARD_PEER_STANDBY
    if (!generation) return false;
#endif
    IOLockLock(lock);
    const bool accepted=phase==Phase::active && !closing && !issued &&
        controller==c && context==h && token==generation;
    if (accepted) {
        issued=urgent=true;
        // Only replace a pending call. If already running, the current
        // callback consumes urgent at entry or when choosing its deadline.
        if (thread_call_cancel(call)) thread_call_enter(call);
    }
    IOLockUnlock(lock);
    return accepted;
}

#ifdef ORCHARD_PEER_TURNS
// Host worker only. The edge has no authority: the next normal turn
// still checks station identity, ports, ownership and the original timer.
bool OrchardPeerPump::pulse(MarvellW8897Controller *c,Host *h,uint64_t generation,unsigned edge) {
#ifdef ORCHARD_PEER_STANDBY
    if (!generation) return false;
#endif
    if (edge!=1 && edge!=2) return false;
    IOLockLock(lock);
    const bool accepted=phase==Phase::active && !closing && edge>notified &&
        controller==c && context==h && token==generation;
    if (accepted) {
        notified=edge;
        sooner=true;
        if (thread_call_cancel(call)) thread_call_enter(call);
    }
    IOLockUnlock(lock);
    return accepted;
}
#endif

void OrchardPeerPump::closeLocked() {
    closing=true;
    if (controller) controller->peerOwner.endAdmission();
}

bool OrchardPeerPump::requestTerminate(IOService *p,IOOptionBits opts) {
    if (p!=getProvider()) return false;
    IOLockLock(lock);
    providerEnding=true;
    closeLocked();
    IOLockUnlock(lock);
    return IOService::requestTerminate(p,opts);
}

bool OrchardPeerPump::terminate(IOOptionBits opts) {
    // An independent attempt cannot drop the child's provider edge in
    // the middle of a callback. A later attempt after the drain is safe.
    IOLockLock(lock);
    closeLocked();
    const bool allowed=providerEnding || phase!=Phase::active;
    IOLockUnlock(lock);
    return allowed && IOService::terminate(opts);
}

bool OrchardPeerPump::willTerminate(IOService *p,IOOptionBits opts) {
    IOLockLock(lock);
    closeLocked();
    IOLockUnlock(lock);
    return IOService::willTerminate(p,opts);
}

bool OrchardPeerPump::didTerminate(IOService *p,IOOptionBits opts,bool *defer) {
    IOLockLock(lock);
    closeLocked();
    const bool wait=phase==Phase::active && p==controller;
    if (wait) {
        if (!deferred) options=opts;
        deferred=true;
        *defer=true;
    }
    IOLockUnlock(lock);
    return wait || IOService::didTerminate(p,opts,defer);
}

void OrchardPeerPump::fired(thread_call_param_t data,thread_call_param_t) {
    static_cast<OrchardPeerPump *>(data)->turn();
}

// The serialized worker retains the controller. No property call on a
// callback gate, under the pump lock or while waiting for creation.
void OrchardPeerPump::reportCreation() {
#ifdef ORCHARD_PEER_RELAY
    const uint32_t bind=controller->peerOwner.bindHistory();
    if (bind!=reportedBind && !controller->isInactive() &&
        controller->setProperty("OrchardPeerBindHistory",bind,32)) reportedBind=bind;
#endif
#ifdef ORCHARD_PEER_START
    const uint32_t step=controller->peerOwner.startHistory();
    if (step!=reportedStart && !controller->isInactive() &&
        controller->setProperty("OrchardPeerStartHistory",step,32)) reportedStart=step;
#endif
#ifdef ORCHARD_PEER_SETUP
    const uint32_t setup=controller->peerOwner.setupHistory();
    if (setup!=reportedSetup && !controller->isInactive() &&
        controller->setProperty("OrchardPeerSetupHistory",setup,32)) reportedSetup=setup;
#endif
    const uint32_t bits=controller->peerOwner.creationHistory();
#ifdef ORCHARD_PEER_STEADY
    // The intermediate snapshots describe attachment, not a family CREATE.
    if (!bits && reported==UINT32_MAX && step>=8 && step<=10) return;
#endif
    if (reported==bits || controller->isInactive()) return;
    reported=bits;
    (void)controller->setProperty("OrchardPeerCreateHistory",bits,32);
}

void OrchardPeerPump::turn() {
    IOLockLock(lock);
    const bool drain=closing || last==Advance::draining;
    const bool measured=urgent && !drain;
#ifdef ORCHARD_PEER_STANDBY
    if (!drain && !token && pendingJoin && last==Advance::parked) {
        token=pendingJoin;
        pendingJoin=0;
    }
#endif
    urgent=false;
#ifdef ORCHARD_PEER_TURNS
    sooner=false;
#endif
    IOLockUnlock(lock);
#ifdef ORCHARD_PEER_ADMISSION
    const auto next=controller->peerOwner.attendedService(controller,context,token,drain,entry);
#else
    const auto next=
#ifdef ORCHARD_PEER_STANDBY
        !token ? controller->peerOwner.standbyService(controller,context,drain) :
#endif
        controller->peerOwner.service(controller,context,token,drain);
#endif
#ifdef ORCHARD_PEER_TURNS
#ifdef ORCHARD_PEER_TRY_SESSION
    // Preserve the collision count across the service and callback halves.
    // A successful pin check alone cannot reset the callback's retry budget.
    using Refresh=OrchardPeerOwner::Refresh;
    const auto claim=next==Advance::renewing ?
        controller->peerOwner.admittedDispatch(controller,context,token,entry,measured) : Refresh::refused;
    if (next==Advance::occupied || claim==Refresh::occupied) {
#else
    if (next==Advance::occupied) {
#endif
        // The requested operation did not enter. An outer check may have
        // run before a busy bind gate. Preserve the original deadline and
        // at most one measured-frame signal.
        IOLockLock(lock);
        if (drain || closing || ++collisions>7) closeLocked();
        else if (measured) urgent=true;
        const unsigned delay=closing ? 1 : 1u<<(collisions-1);
        uint64_t retry=0;
        clock_interval_to_deadline(delay,kMillisecondScale,&retry);
        thread_call_enter_delayed(call,retry);
        IOLockUnlock(lock);
        return;
    }
    collisions=0;
#endif
#ifdef ORCHARD_PEER_STEADY
    if (!token && next==Advance::waiting) reportCreation();
#endif
#ifdef ORCHARD_PEER_DEMAND
    // A late CREATE may never arrive. Publish changes to the offer
    // history while parked, still outside the gate and all locks.
    if (next==Advance::parked) reportCreation();
#endif
    if (next==Advance::done || next==Advance::draining) reportCreation();
#ifdef ORCHARD_PEER_START
    if (last==Advance::rejected && next==Advance::rejected) reportCreation();
#endif
    // A first rejection precedes the worker pin. Once engaged, only
    // done permits dropping the pins; a refused callback is not a stop.
    if (next==Advance::done || (last==Advance::rejected && next==Advance::rejected))
        return finish();
#ifndef ORCHARD_PEER_TRY_SESSION
    using Refresh=OrchardPeerOwner::Refresh;
#endif
    bool waiting=false,failed=false,listening=false;
    if (measured) {
#ifdef ORCHARD_PEER_TRY_SESSION
        failed=claim!=Refresh::claimed;
    } else if (next==Advance::renewing) {
        const auto caps=claim;
#else
        failed=next!=Advance::renewing || !controller->peerOwner.dispatchManagement(controller,context,token);
    } else if (next==Advance::renewing) {
        const auto caps=controller->peerOwner.refreshCapabilities(controller,context,token);
#endif
        waiting=caps==Refresh::waiting;
        failed=caps==Refresh::refused;
        if (caps==Refresh::claimed) {
            reportCreation();
#ifdef ORCHARD_PEER_DEVICE
#ifdef ORCHARD_PEER_FOLLOW
            if (homeTurns && !controller->isInactive() && !controller->peerOwner.stopping()) {
                const auto bits=MarvellW8897MlanHost::followHistory(context,token);
                if (bits && bits!=followEvidence &&
                    controller->setProperty("OrchardPeerFollow",bits,32)) followEvidence=bits;
            }
#endif
            // One arm, then bounded worker wakeups for evidence and removal.
            // No polling on the MLAN thread or indefinite high-rate timer.
            if (homeTurns<20 && !controller->isInactive() && !controller->peerOwner.stopping()) {
                const auto status=MarvellW8897MlanHost::homeTurn(context,token,!homeTurns,listening);
                if (status && homeStatus!=status) {
                    homeStatus=status;
                    (void)controller->setProperty("OrchardPeerDiscovery",status,32);
                }
#ifdef ORCHARD_HOME_RECEIPTS
                if (status) {
                    const auto evidence=MarvellW8897MlanHost::homeReceipts(context,token);
                    if (evidence && evidence!=homeEvidence &&
                        controller->setProperty("OrchardPeerHomeReceipts",evidence,32))
                        homeEvidence=evidence;
                }
#endif
                if (!listening || ++homeTurns==20) {
                    homeTurns=20;
                    listening=false;
                }
            }
#endif
        }
    }
    IOLockLock(lock);
    const bool stopping=drain || closing || failed || next==Advance::draining || next==Advance::rejected;
    if (stopping) closeLocked();
    const auto state=stopping ? Advance::draining : next;
    if (state!=last) interval=0;
    last=state;
#ifdef ORCHARD_PEER_STANDBY
    if (state==Advance::parked) {
        interval=250;
        if (pendingJoin) sooner=true;
    } else
#endif
    if (state==Advance::renewing && listening) interval=8;
    else if (state==Advance::renewing && !waiting) interval=250;
    else {
        // Firmware evidence expires at 100 ms. Do not wait a full
        // period between the first request and reading its response.
        const unsigned cap=stopping ? 250 : waiting ? 16 : 64;
        interval=!interval ? 4 : interval<cap/2 ? 2*interval : cap;
    }
    uint64_t deadline=0;
    clock_interval_to_deadline(interval,kMillisecondScale,&deadline);
#ifdef ORCHARD_PEER_TURNS
    if ((urgent || sooner) && !stopping) thread_call_enter(call);
#else
    if (urgent && !stopping) thread_call_enter(call);
#endif
    else thread_call_enter_delayed(call,deadline);
    IOLockUnlock(lock);
}

void OrchardPeerPump::finish() {
    IOLockLock(lock);
    auto *c=controller;
    const bool notify=deferred;
    const auto opts=options;
    phase=Phase::finished;
    controller=nullptr;
    context=nullptr;
    token=0;
    deferred=false;
    IOLockUnlock(lock);
    if (notify) {
        bool defer=false;
        IOService::didTerminate(c,opts,&defer);
    }
    c->release();
    release();
}

void OrchardPeerPump::free() {
    if (call) thread_call_free(call);
#ifdef ORCHARD_PEER_ADMISSION
    entry.remove();
#endif
    if (lock) IOLockFree(lock);
    IOService::free();
}
