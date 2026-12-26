// SPDX-License-Identifier: GPL-2.0-only
// runAction is synchronous. Nothing in the gate waits for BSD or MLAN.
OrchardPeerOwner::Advance OrchardPeerOwner::advance(MarvellW8897Controller *controller,
                                                   const Start *start,bool shutdown) {
    if (!controller || &controller->peerOwner!=this || !current_thread() ||
        (start && (shutdown || !start->token || start->token>UINT32_MAX ||
                   !start->call || !start->check))) return Advance::rejected;
    auto *wifi=controller->getWorkQueue();
    auto *net=controller->getWorkLoop();
    auto *irq=controller->fMlanWorkLoop;
    if (!wifi || !net || !irq || net==wifi || net==irq || irq==wifi) return Advance::rejected;
    const auto outside=[&] {
        return controller->getWorkQueue()==wifi && controller->getWorkLoop()==net &&
               controller->fMlanWorkLoop==irq && !wifi->inGate() && !wifi->onThread() &&
               !net->inGate() && !net->onThread() && !irq->inGate() && !irq->onThread();
    };
    if (!outside()) return Advance::rejected;
    if (shutdown) __atomic_store_n(&closing,true,__ATOMIC_RELEASE);
    Guard worker(progressing);
    if (!worker) return shutdown ? Advance::draining : Advance::rejected;
    if (!shutdown && stopping()) return Advance::rejected;

    enum class Step { reject, wait, publish, renew, detach, drain, done
#ifdef ORCHARD_PEER_RELAY
        , bind
#endif
#ifdef ORCHARD_PEER_STANDBY
        , parked
#endif
    };
    struct Turn {
        MarvellW8897Controller *controller;
        IO80211WorkQueue *wifi;
        IOWorkLoop *net,*irq;
        const Start *start;
        bool shutdown,entered=false;
        Step next=Step::reject;
    } turn{controller,wifi,net,irq,start,shutdown};
    auto gated=[](OSObject *target,void *arg,void *,void *,void *) -> IOReturn {
        if (!arg) return kIOReturnBadArgument;
        auto &t=*static_cast<Turn *>(arg);
        auto *c=t.controller;
        if (t.entered || target!=c || c->getWorkQueue()!=t.wifi || !t.wifi->inGate() ||
            t.wifi->onThread() || c->getWorkLoop()!=t.net || c->fMlanWorkLoop!=t.irq ||
            t.net->inGate() || t.net->onThread() || t.irq->inGate() || t.irq->onThread())
            return kIOReturnNotReady;
        t.entered=true;
        auto &o=c->peerOwner;
        Stage currentStage;
        {
            Guard guard(o.busy);
            if (!guard || (o.card && (o.card!=c || o.queue!=t.wifi))) return kIOReturnNotReady;
            currentStage=o.stage;
            if (t.shutdown) {
                if (currentStage==Stage::idle || currentStage==Stage::retired) t.next=Step::done;
                else if (currentStage==Stage::stopped) t.next=Step::detach;
#ifdef ORCHARD_PEER_STEADY
            } else if (currentStage==Stage::staged && !t.start) {
                // The attended port is still private. Revalidate on the Wi-Fi
                // queue before each off-gate operation, including delayed turns.
                if (o.task.last!=Advance::waiting || !o.inactivePort() || o.task.token ||
                    !o.valid() || !o.publishing(timeNS()) || !o.peer || !o.port ||
                    o.peer->isInactive() || o.port->isInactive() || o.peer->getBSDInterface() ||
                    o.peer->getController()!=c || o.peer->getInterfaceRole()!=APPLE80211_VIF_AWDL ||
                    o.network!=o.offered || o.port->published()) return kIOReturnNotReady;
                t.next=Step::publish;
#endif
            } else if (currentStage==Stage::waiting && !t.start) {
                if (!o.valid() || o.port->isInactive() || !o.publishing(timeNS())) return kIOReturnNotReady;
#ifdef ORCHARD_PEER_RELAY
                if (!o.port->published()) {
                    if ((o.inactivePort() && (o.task.last!=Advance::waiting || o.task.token)) ||
                        !o.network || !o.offered || !o.peer || o.peer->isInactive() ||
                        o.peer->getBSDInterface()) return kIOReturnNotReady;
                    t.next=Step::bind;
                }
#else
                if (!o.port->published()) t.next=Step::wait;
#endif
#ifdef ORCHARD_PEER_STANDBY
            } else if (currentStage==Stage::parked && !t.start) {
                if (o.cache.phase!=Cache::current || !o.cache.standby || !o.cacheMatches(0,false,true) ||
                    !o.checkStandby(o.task.token)) return kIOReturnNotReady;
                t.next=o.task.token ? Step::renew : Step::parked;
#endif
            }
        }
        if (t.next!=Step::reject) return kIOReturnSuccess;
        if (t.shutdown) {
            if (currentStage==Stage::detached) t.next=o.retire() ? Step::done : Step::drain;
            else t.next=o.stop() ? Step::detach : Step::drain;
        } else if (currentStage==Stage::idle && t.start) {
            if (o.prepare(c,t.start->token,t.start->call,t.start->check)) t.next=Step::publish;
#ifdef ORCHARD_PEER_STANDBY
        } else if (currentStage==Stage::idle && !t.start && o.task.controller==c &&
                   o.task.context==c->fMlanContext && !o.task.token && o.task.last==Advance::rejected) {
#ifdef ORCHARD_PEER_STEADY
            if (o.attachPeer(c,0,&o.task.call,ownsCreation,true)) t.next=Step::wait;
#else
            if (o.attachPeer(c,0,&o.task.call,ownsCreation,true)) t.next=Step::publish;
#endif
#endif
        } else if (currentStage==Stage::waiting && !t.start && o.witness()) {
#ifdef ORCHARD_PEER_STANDBY
            if (o.inactivePort()) t.next=Step::parked;
            else
#endif
            t.next=Step::renew;
        }
#ifdef ORCHARD_PEER_STANDBY
        if (t.next==Step::parked) {
            bool waiting=false;
            if (!o.publishCapabilities(waiting) || !waiting) return kIOReturnNotReady;
        }
#endif
        return kIOReturnSuccess;
    };
    if (wifi->runAction(gated,controller,&turn,nullptr,nullptr,nullptr)!=kIOReturnSuccess ||
        !turn.entered || !outside()) {
        if (turn.next==Step::publish || turn.next==Step::renew)
            __atomic_store_n(&closing,true,__ATOMIC_RELEASE);
        return stopping() ? Advance::draining : Advance::rejected;
    }
    if (!shutdown && stopping()) return Advance::draining;
    switch (turn.next) {
    case Step::wait: return Advance::waiting;
#ifdef ORCHARD_PEER_RELAY
    case Step::bind: {
        // The worker pin protects the port across all three turns. Neither
        // network attachment nor a BSD callback waits on this worker.
        auto step=bindHistory();
#ifdef ORCHARD_PEER_BIND_GUARD
        auto permitted=[](const void *context) {
            auto &o=*static_cast<const OrchardPeerOwner *>(context);
            return !o.stopping() && o.publishing(timeNS()) && !o.stopping();
        };
        if (!port->bindRegistered(step,{this,permitted})) break;
#else
        if (!port->bindRegistered(step)) break;
#endif
        __atomic_store_n(&bindStep,step,__ATOMIC_RELEASE);
        return Advance::waiting;
    }
#endif
#ifdef ORCHARD_PEER_STANDBY
    case Step::parked: return Advance::parked;
#endif
    case Step::publish:
        if (publish()) return Advance::waiting;
        break;
    case Step::renew:
        if (refresh()) return Advance::renewing;
        break;
    case Step::detach:
        disconnect();
        return Advance::draining;
    case Step::drain: return Advance::draining;
    case Step::done: return Advance::done;
    case Step::reject: return Advance::rejected;
    }
    // Never repeat registration or a firmware submission after an error.
    __atomic_store_n(&closing,true,__ATOMIC_RELEASE);
    return Advance::draining;
}
