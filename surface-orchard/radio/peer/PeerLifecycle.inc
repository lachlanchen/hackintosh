// SPDX-License-Identifier: GPL-2.0-only
#ifdef ORCHARD_PEER_TRY_PUBLISH
// Only the pinned worker can continue a partially published port.
// Never let a retry repeat Start or run an idle/renewal call on this grant.
bool OrchardPeerOwner::mayEnter(const Start *start) const {
#ifdef ORCHARD_PEER_TRY_SESSION
    if (task.last==Advance::parked) return !start;
#endif
    if (task.last==Advance::waiting) return !start;
    return task.last==Advance::rejected && task.token==(start ? start->token : 0);
}
#endif
// runAction is synchronous. Nothing in the gate waits for BSD or MLAN.
OrchardPeerOwner::Advance OrchardPeerOwner::advance(MarvellW8897Controller *controller,
#ifdef ORCHARD_PEER_ADMISSION
                                                   const Start *start,bool shutdown,OrchardPeerEntry *entry) {
    const auto refused=entry ? Advance::unentered : Advance::rejected;
#else
                                                   const Start *start,bool shutdown) {
    constexpr auto refused=Advance::rejected;
#endif
    if (!controller || &controller->peerOwner!=this || !current_thread() ||
        (start && (shutdown || !start->token || start->token>UINT32_MAX ||
                   !start->call || !start->check))) return refused;
    auto *wifi=controller->getWorkQueue();
    auto *net=controller->getWorkLoop();
    auto *irq=controller->fMlanWorkLoop;
    if (!wifi || !net || !irq || net==wifi || net==irq || irq==wifi) return refused;
    const auto outside=[&] {
        return controller->getWorkQueue()==wifi && controller->getWorkLoop()==net &&
               controller->fMlanWorkLoop==irq && !wifi->inGate() && !wifi->onThread() &&
               !net->inGate() && !net->onThread() && !irq->inGate() && !irq->onThread();
    };
    if (!outside()) return refused;
    if (shutdown) __atomic_store_n(&closing,true,__ATOMIC_RELEASE);
    Guard worker(progressing);
    if (!worker) return shutdown ? Advance::draining : refused;
    if (!shutdown && stopping()) return refused;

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
#ifdef ORCHARD_PEER_ADMISSION
        OrchardPeerEntry *permit=nullptr;
#ifdef ORCHARD_PEER_TRY_PUBLISH
        bool missed=false;
#ifdef ORCHARD_PEER_TRY_SESSION
        bool parked=false;
        bool authorized() const {
            if (shutdown) return permit->attached(controller,wifi);
            return parked ? permit->holds(controller,wifi,timeNS()) : permit->current(controller,wifi,timeNS());
        }
#endif
#endif
#endif
    } turn{controller,wifi,net,irq,start,shutdown};
    auto gated=[](OSObject *target,void *arg,void *,void *,void *) -> IOReturn {
        if (!arg) return kIOReturnBadArgument;
        auto &t=*static_cast<Turn *>(arg);
        auto *c=t.controller;
        if (t.entered || target!=c || c->getWorkQueue()!=t.wifi || !t.wifi->inGate() ||
            t.wifi->onThread() || c->getWorkLoop()!=t.net || c->fMlanWorkLoop!=t.irq ||
            t.net->inGate() || t.net->onThread() || t.irq->inGate() || t.irq->onThread())
            return kIOReturnNotReady;
#ifdef ORCHARD_PEER_ADMISSION
#ifdef ORCHARD_PEER_TRY_SESSION
        if (t.permit && !t.authorized()) return kIOReturnNotReady;
        if (t.permit && !t.shutdown && (c->peerOwner.stopping() ||
#else
        if (t.permit && (!t.permit->current(c,t.wifi,timeNS()) || c->peerOwner.stopping() ||
#endif
                         c->isInactive() || c->isCommandProhibited(0))) return kIOReturnNotReady;
#endif
        t.entered=true;
        auto &o=c->peerOwner;
        Stage currentStage;
        {
            Guard guard(o.busy);
            if (!guard || (o.card && (o.card!=c || o.queue!=t.wifi))) return kIOReturnNotReady;
            currentStage=o.stage;
#ifdef ORCHARD_PEER_TRY_SESSION
            if (t.parked && currentStage!=Stage::parked) return kIOReturnNotReady;
#endif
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
#ifdef ORCHARD_PEER_ADMISSION
#ifdef ORCHARD_PEER_TRY_SESSION
    turn.permit=entry;
    turn.parked=entry && !shutdown && task.last==Advance::parked;
    if (entry && (task.controller!=controller || (!shutdown && !mayEnter(start)) ||
                  !turn.authorized())) return Advance::unentered;
#elif defined(ORCHARD_PEER_TRY_PUBLISH)
    if (entry && (shutdown || task.controller!=controller || !mayEnter(start) ||
                  !entry->current(controller,wifi,timeNS()))) return Advance::unentered;
#else
    if (entry && (shutdown || task.controller!=controller || task.token!=(start ? start->token : 0) ||
                  task.last!=Advance::rejected || !entry->current(controller,wifi,timeNS()))) return Advance::unentered;
#endif
#ifndef ORCHARD_PEER_TRY_SESSION
    turn.permit=entry;
#endif
    const auto status=entry ? entry->attempt(gated,&turn) :
                              wifi->runAction(gated,controller,&turn,nullptr,nullptr,nullptr);
    if (entry && status==kIOReturnCannotLock && !turn.entered && outside() && !stopping() &&
#ifdef ORCHARD_PEER_TRY_SESSION
        !controller->isInactive() && !controller->isCommandProhibited(0) && turn.authorized()) return Advance::occupied;
#else
        !controller->isInactive() && entry->current(controller,wifi,timeNS())) return Advance::occupied;
#endif
    if (entry && !turn.entered) return Advance::unentered;
    if (status!=kIOReturnSuccess ||
#else
    if (wifi->runAction(gated,controller,&turn,nullptr,nullptr,nullptr)!=kIOReturnSuccess ||
#endif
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
#ifdef ORCHARD_PEER_TRY_PUBLISH
        // Binding releases the port lock before inspecting or publishing
        // its ifnet. Do not reintroduce a blocking gate in that handoff.
        auto enter=[](void *ctx,const void *requestedQueue,OrchardBindPermit::Body body,void *data) {
            auto &t=*static_cast<Turn *>(ctx);
            if (t.missed || !body || !data || !t.permit || t.wifi!=requestedQueue ||
                t.wifi->inGate() || t.wifi->onThread() ||
                !t.permit->current(t.controller,t.wifi,timeNS())) return false;
            struct Call {
                Turn &turn;
                OrchardBindPermit::Body body;
                void *data;
                bool entered=false,ok=false;
            } call{t,body,data};
            auto run=[](OSObject *target,void *raw,void *,void *,void *) -> IOReturn {
                if (!raw) return kIOReturnBadArgument;
                auto &v=*static_cast<Call *>(raw);
                auto &t=v.turn;
                auto *c=t.controller;
                if (v.entered || target!=c || c->getWorkQueue()!=t.wifi || !t.wifi->inGate() ||
                    t.wifi->onThread() || c->getWorkLoop()!=t.net || c->fMlanWorkLoop!=t.irq ||
                    t.net->inGate() || t.net->onThread() || t.irq->inGate() || t.irq->onThread() ||
                    c->peerOwner.stopping() || c->isInactive() || c->isCommandProhibited(0) ||
                    !t.permit->current(c,t.wifi,timeNS())) return kIOReturnNotReady;
                v.entered=true;
                v.ok=v.body(v.data);
                return v.ok ? kIOReturnSuccess : kIOReturnNotReady;
            };
            const auto result=t.permit->attempt(run,&call);
            t.missed=result==kIOReturnCannotLock && !call.entered;
            return result==kIOReturnSuccess && call.entered && call.ok;
        };
        if (!port->bindRegistered(step,{this,permitted,&turn,enter})) {
            if (turn.missed && step==bindHistory() && (step==1 || step==2) && outside() &&
                entry && entry->current(controller,wifi,timeNS()) && permitted(this) &&
                !controller->isInactive() && !controller->isCommandProhibited(0)) return Advance::occupied;
            break;
        }
#else
        if (!port->bindRegistered(step,{this,permitted})) break;
#endif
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
