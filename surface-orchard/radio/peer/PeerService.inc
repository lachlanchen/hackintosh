// SPDX-License-Identifier: GPL-2.0-only
// The outer network worker owns the Context (not an OSObject) and a
// controller reference until done. These additional retains protect the
// asynchronous interval between BSD registration and final detachment.
OrchardPeerOwner::Advance OrchardPeerOwner::service(MarvellW8897Controller *c,
        MarvellW8897MlanHost::Context *ctx,uint64_t token,bool shutdown) {
#ifdef ORCHARD_PEER_STANDBY
    if (!token) return Advance::rejected;
    return servicePort(c,ctx,token,shutdown,false);
}

#ifdef ORCHARD_PEER_ADMISSION
OrchardPeerOwner::Advance OrchardPeerOwner::attendedService(MarvellW8897Controller *c,
        MarvellW8897MlanHost::Context *ctx,uint64_t token,bool shutdown,OrchardPeerEntry &entry) {
    return servicePort(c,ctx,token,shutdown,!token,&entry);
#else
OrchardPeerOwner::Advance OrchardPeerOwner::standbyService(MarvellW8897Controller *c,
        MarvellW8897MlanHost::Context *ctx,bool shutdown) {
    return servicePort(c,ctx,0,shutdown,true);
#endif
}

OrchardPeerOwner::Advance OrchardPeerOwner::servicePort(MarvellW8897Controller *c,
#ifdef ORCHARD_PEER_ADMISSION
        MarvellW8897MlanHost::Context *ctx,uint64_t token,bool shutdown,bool standby,OrchardPeerEntry *entry) {
#else
        MarvellW8897MlanHost::Context *ctx,uint64_t token,bool shutdown,bool standby) {
#endif
#endif
    if (!c || &c->peerOwner!=this || !ctx ||
#ifdef ORCHARD_PEER_STANDBY
        (standby!=!token) ||
#else
        !token ||
#endif
        token>UINT32_MAX ||
        !current_thread() || c->fMlanContext!=ctx) return Advance::rejected;
#ifdef ORCHARD_PEER_TURNS
    Guard pinned(task.serial);
    if (!pinned) {
        if (!shutdown && !stopping()) return Advance::occupied;
        endAdmission();
        return Advance::draining;
    }
#ifdef ORCHARD_PEER_STANDBY
    // An idle check pins the task but changes no pins or link. Only
    // take busy on the gate; an earlier family CREATE must get its turn.
    if (standby && !shutdown && !stopping() && task.last==Advance::parked) {
        if (task.controller!=c || task.context!=ctx || task.token || task.infra!=c->wifi ||
            task.wifi!=c->getWorkQueue() || task.net!=c->getWorkLoop() || task.irq!=c->fMlanWorkLoop)
            return Advance::rejected;
#ifdef ORCHARD_PEER_TRY_SESSION
        const auto result=advance(c,nullptr,false,entry);
        if ((result==Advance::parked || result==Advance::occupied) && !stopping()) return result;
#else
        if (advance(c,nullptr)==Advance::parked && !stopping()) return Advance::parked;
#endif
        endAdmission();
        return Advance::draining;
    }
#endif
#endif
    Guard running(task.worker);
    if (!running) {
#ifdef ORCHARD_PEER_TURNS
        if (!shutdown && !stopping()) return Advance::occupied;
#else
        if (!shutdown) return Advance::rejected;
#endif
        __atomic_store_n(&closing,true,__ATOMIC_RELEASE);
        return Advance::draining;
    }
    if (task.last==Advance::done) return shutdown ? Advance::done : Advance::rejected;
    auto wifi=c->getWorkQueue();
    auto net=c->getWorkLoop();
    auto irq=c->fMlanWorkLoop;
    if (!wifi || !net || !irq || net==irq || net==wifi || irq==wifi ||
        wifi->inGate() || wifi->onThread() || net->inGate() || net->onThread() ||
        irq->inGate() || irq->onThread()) return Advance::rejected;
    const bool first=!task.controller;
    if (first) {
        Guard guard(busy);
        if (!guard || stage!=Stage::idle) return Advance::rejected;
        if (shutdown || stopping()) {
            __atomic_store_n(&closing,true,__ATOMIC_RELEASE);
            return task.last=Advance::done;
        }
        auto infra=c->wifi;
        if (!infra || infra->isInactive() || c->isInactive() || c->isCommandProhibited(0))
            return Advance::rejected;
        c->retain();
        infra->retain();
        wifi->retain();
        net->retain();
        irq->retain();
        task.controller=c;
        task.infra=infra;
        task.wifi=wifi;
        task.net=net;
        task.irq=irq;
        task.context=ctx;
        task.token=token;
    } else if (task.controller!=c ||
#ifndef ORCHARD_PEER_STANDBY
               task.token!=token ||
#endif
               task.context!=ctx ||
               task.wifi!=wifi || task.net!=net || task.irq!=irq) {
        return Advance::rejected;
#ifdef ORCHARD_PEER_STANDBY
    } else if (task.token!=token) {
        if (task.token || !token || task.last!=Advance::parked) return Advance::rejected;
        // A card capability getter holds busy, but not task.worker.
        Guard guard(busy);
#ifdef ORCHARD_PEER_TRY_SESSION
        // Cancellation can race the standby getter before promotion.
        // Keep every pin, but use teardown backoff, not the 1 ms
        // retry for an interrupted active turn.
        if (!guard && (shutdown || stopping())) {
            endAdmission();
            return Advance::draining;
        }
#endif
        if (!guard) return Advance::occupied;
        task.token=token;
#endif
    }
    bool drain=shutdown || stopping() || task.last==Advance::draining ||
        c->wifi!=task.infra || task.infra->isInactive() || c->isInactive() ||
        c->isCommandProhibited(0);
    if (!drain && task.last==Advance::renewing) {
        // A completed registration outlives the short CREATE window, not
        // the original station. Never renew again just because it expired.
        Guard guard(busy);
        if (!guard) return stopping() ? Advance::draining : Advance::renewing;
        const auto now=timeNS();
        if (stage==Stage::checking && connected() && port && port->published() &&
            !port->isInactive() && peer && !peer->isInactive() && bound && now>=bound &&
            (claimed ? callbacks.paired && callbacks.paired(host,initial) :
                       creating(now)) && !stopping()) return Advance::renewing;
        __atomic_store_n(&closing,true,__ATOMIC_RELEASE);
        drain=true;
    }
    const Start start{token,&task.call,ownsCreation};
#ifdef ORCHARD_PEER_TRY_PUBLISH
#ifdef ORCHARD_PEER_TRY_SESSION
    const bool continuing=!first && entry && !drain &&
        (task.last==Advance::waiting || task.last==Advance::parked);
#else
    const bool continuing=!first && entry && !drain && task.last==Advance::waiting;
#endif
#endif
#ifdef ORCHARD_PEER_ADMISSION
    const auto result=first && entry && drain ? Advance::done :
#else
    const auto result=
#endif
        advance(c,first &&
#ifdef ORCHARD_PEER_STANDBY
        !standby &&
#endif
        !drain ? &start : nullptr,drain
#ifdef ORCHARD_PEER_TRY_SESSION
        // Even a loss of pairing on this turn can start shutdown. A busy
        // gate means retry cleanup, never abandon the retained controller.
        ,entry
#elif defined(ORCHARD_PEER_TRY_PUBLISH)
        ,(first && !drain) || continuing ? entry : nullptr
#elif defined(ORCHARD_PEER_ADMISSION)
        ,first && !drain ? entry : nullptr
#endif
    );
#ifdef ORCHARD_PEER_TRY_PUBLISH
    // A missed turn after attachment keeps all five pins. Only a busy
    // gate is retryable. Expiry or cancellation must drain the live port.
    if (continuing && result==Advance::occupied && !stopping()) return result;
#endif
#ifdef ORCHARD_PEER_ADMISSION
    // A failed try never entered the gate. Drop every temporary pin
    // before the pump can observe another context or a cancellation.
    const bool unentered=first && !drain && entry &&
        (result==Advance::occupied || result==Advance::unentered);
    if (unentered || (result==Advance::done && drain)) {
        if (!unentered) {
            task.call.cancel();
            task.last=Advance::done;
        }
#else
    if (result==Advance::done && drain) {
        task.call.cancel();
        task.last=Advance::done;
#endif
        task.context=nullptr;
        task.token=0;
        OSSafeReleaseNULL(task.irq);
        OSSafeReleaseNULL(task.net);
        OSSafeReleaseNULL(task.wifi);
        OSSafeReleaseNULL(task.infra);
        OSSafeReleaseNULL(task.controller);
#ifdef ORCHARD_PEER_ADMISSION
        if (unentered) return result==Advance::occupied ? result : Advance::rejected;
#endif
        return Advance::done;
    }
    if (drain || stopping() || (result!=Advance::waiting && result!=Advance::renewing
#ifdef ORCHARD_PEER_STANDBY
        && result!=Advance::parked
#endif
    )) {
        __atomic_store_n(&closing,true,__ATOMIC_RELEASE);
        return task.last=Advance::draining;
    }
    return task.last=result;
}

bool OrchardPeerOwner::dispatchManagement(MarvellW8897Controller *c,
        MarvellW8897MlanHost::Context *ctx,uint64_t token) {
    return dispatch(c,ctx,token,nullptr);
}

OrchardPeerOwner::Refresh OrchardPeerOwner::refreshCapabilities(MarvellW8897Controller *c,
        MarvellW8897MlanHost::Context *ctx,uint64_t token) {
    bool waiting=true;
    if (!dispatch(c,ctx,token,&waiting)) return Refresh::refused;
    return waiting ? Refresh::waiting : Refresh::claimed;
}

#ifdef ORCHARD_PEER_TRY_SESSION
OrchardPeerOwner::Refresh OrchardPeerOwner::admittedDispatch(MarvellW8897Controller *c,
        MarvellW8897MlanHost::Context *ctx,uint64_t token,OrchardPeerEntry &entry,bool measured) {
    bool occupied=false,waiting=false;
    if (!dispatch(c,ctx,token,measured ? nullptr : &waiting,&entry,&occupied))
        return occupied ? Refresh::occupied : Refresh::refused;
    return waiting ? Refresh::waiting : Refresh::claimed;
}

bool OrchardPeerOwner::dispatch(MarvellW8897Controller *c,
        MarvellW8897MlanHost::Context *ctx,uint64_t token,bool *waiting,
        OrchardPeerEntry *entry,bool *occupied) {
    if (!!entry!=!!occupied) return false;
#else
bool OrchardPeerOwner::dispatch(MarvellW8897Controller *c,
        MarvellW8897MlanHost::Context *ctx,uint64_t token,bool *waiting) {
#endif
#ifdef ORCHARD_PEER_TURNS
    // Only service() changes the pins. The family can finish its own
    // typed request under the gate before our callback gets that gate.
    Guard worker(task.serial);
#else
    Guard worker(task.worker);
#endif
    if (!worker || !c || !ctx || !token || !current_thread() || stopping() ||
        &c->peerOwner!=this || task.controller!=c || task.context!=ctx ||
        task.token!=token || task.last!=Advance::renewing) return false;
    auto available=[&] {
        return !stopping() && task.wifi && task.net && task.irq &&
#ifdef ORCHARD_PEER_TRY_SESSION
            (!entry || entry->holds(c,task.wifi,timeNS())) &&
#endif
            task.wifi==c->getWorkQueue() && task.net==c->getWorkLoop() && task.irq==c->fMlanWorkLoop &&
            c->fMlanContext==ctx && c->wifi==task.infra && !c->isInactive() &&
            !c->isCommandProhibited(0) && !task.wifi->onThread() && !task.net->onThread() &&
            !task.irq->onThread() && !task.net->inGate() && !task.irq->inGate();
    };
    if (!available() || task.wifi->inGate()) return false;
    struct Turn {
        MarvellW8897Controller *card;
        decltype(available) &ok;
        thread_t caller;
        bool *waiting;
        bool entered=false,delivered=false;
    } turn{c,available,current_thread(),waiting};
    auto gated=[](OSObject *target,void *arg,void *,void *,void *) -> IOReturn {
        if (!arg) return kIOReturnBadArgument;
        auto &t=*static_cast<Turn *>(arg);
        if (t.entered || t.caller!=current_thread() || target!=t.card || !t.ok()) return kIOReturnNotReady;
        auto &o=t.card->peerOwner;
        if (!o.task.wifi->inGate()) return kIOReturnNotReady;
#ifdef ORCHARD_PEER_TURNS
        Guard receipt(o.task.worker);
        if (!receipt) return kIOReturnNotReady;
#endif
        t.entered=true;
        t.delivered=t.waiting ? o.publishCapabilities(*t.waiting) : o.management();
        return t.delivered ? kIOReturnSuccess : kIOReturnNotReady;
    };
#ifdef ORCHARD_PEER_TRY_SESSION
    if (entry) {
        const auto rc=entry->attempt(gated,&turn);
        *occupied=rc==kIOReturnCannotLock && !turn.entered && available() && !task.wifi->inGate();
#ifdef ORCHARD_PEER_INTENT
        // Keep the worker's pins, but never touch ifnet flags inside a
        // Wi-Fi callback. Only a completed claim can finish a pending UP.
        if (rc==kIOReturnSuccess && turn.entered && turn.delivered && waiting && !*waiting &&
            port && available() && !task.wifi->inGate()) port->resumeRequested();
#endif
        return rc==kIOReturnSuccess && turn.entered && turn.delivered && available() && !task.wifi->inGate();
    }
#endif
    return task.wifi->runAction(gated,c,&turn,nullptr,nullptr,nullptr)==kIOReturnSuccess &&
        turn.entered && turn.delivered && available() && !task.wifi->inGate();
}

bool OrchardPeerOwner::ownsCreation(IO80211Controller *source,const void *p,unsigned n) {
    // Installed solely by service() for this controller's own dispatch.
    auto *c=static_cast<MarvellW8897Controller *>(source);
    auto &o=c->peerOwner;
    const auto &t=o.task;
    return t.writer && t.writer==current_thread() && t.controller==c && t.infra==o.station &&
        t.wifi==o.queue && t.token==o.generation && t.context==o.host &&
        t.last==Advance::renewing && p==&t.command && n==sizeof(t.command);
}

IOReturn OrchardPeerOwner::submit(IO80211SkywalkInterface *sender,Creation &op) {
    // A trusted producer must normalize the original kernel operation
    // before entry. Do not construct a Creation from a raw ioctl pointer.
    Guard running(task.worker);
    if (!running || !sender || !task.wifi || !task.wifi->inGate() || !current_thread() ||
        op.used || sender!=task.infra || task.last!=Advance::renewing) return kIOReturnNotReady;
    op.used=true;
    return finishCreation(sender,op,nullptr);
}

IOReturn OrchardPeerOwner::typedCreation(IO80211SkywalkInterface *sender,
                                        apple80211_virt_if_create_data &request) {
    // An existing dispatch can only enter with our exact owned copy.
    // A different typed call must acquire its own turn, even on reentry.
    if (&request==&task.command) return create(sender,&request);
#ifdef ORCHARD_PEER_DEMAND
    // The AP joined before the family requested its peer. Check the
    // original DOWN port under the same worker pin as the normal path.
    Guard running(task.worker);
    if (running && task.last==Advance::parked) return nameStandby(sender,request,true,running);
#endif
    // Internal submissions above do not prove that the family asked.
    note(CreationBit::entered);
    auto refuse=[&](CreationBit bit) {
        note(bit);
        return kIOReturnNotReady;
    };
#ifndef ORCHARD_PEER_DEMAND
    Guard running(task.worker);
#endif
    if (!running || !sender || !task.wifi || !task.wifi->inGate() || !current_thread() ||
        sender!=task.infra || task.last!=Advance::renewing) return refuse(CreationBit::notReady);
    const auto original=request;
    if (original.role!=APPLE80211_VIF_AWDL) {
        note(CreationBit::otherRole);
        return kIOReturnUnsupported;
    }
    orchard_peer_registration fresh{};
    {
        Guard guard(busy);
#ifdef ORCHARD_PEER_STANDBY
        if (guard && task.namedByFamily && !claimed) return refuse(CreationBit::notReady);
#endif
#ifdef ORCHARD_PEER_STATION
        // A repeat of a committed family CREATE is a name lookup only.
        // Do not renew the lease, change either MAC or open output again.
        if (guard && claimed && task.namedByFamily && !task.writer && stage==Stage::checking && valid()) {
            const uint8_t empty[16]={};
            if (original.version!=1 || original.unk1 ||
                (__builtin_memcmp(original.bsd_name,empty,sizeof(empty)) &&
                 __builtin_memcmp(original.bsd_name,assigned.name,sizeof(empty))))
                return refuse(CreationBit::denied);
            if (__builtin_memcmp(original.mac,initial.local[1],6))
                return refuse(CreationBit::differentAddress);
            if (!checkedChannel(sender) || stopping() || __builtin_memcmp(&request,&original,sizeof(request)))
                return refuse(CreationBit::notReady);
            __builtin_memcpy(request.bsd_name,assigned.name,sizeof(assigned.name));
            return kIOReturnSuccess;
        }
#endif
        if (!guard || claimed || task.writer || stage!=Stage::checking || !valid())
            return refuse(CreationBit::notReady);
        if (!creating(timeNS())) return refuse(CreationBit::tooLate);
        if (!MarvellW8897MlanHost::readPeer(host,generation,true,fresh) ||
            !orchard_registration_renewed(&initial,&fresh,bound) ||
            !valid()) return refuse(creating(timeNS()) ? CreationBit::noPair : CreationBit::tooLate);
        if (!creating(timeNS())) return refuse(CreationBit::tooLate);
        if (__builtin_memcmp(original.mac,fresh.local[1],6)) note(CreationBit::differentAddress);
    }
    Creation op(fresh,original);
    op.used=true;
    const auto rc=finishCreation(sender,op,&request);
    note(rc==kIOReturnSuccess ? CreationBit::nameReturned : CreationBit::denied);
#ifdef ORCHARD_PEER_TURNS
    if (rc==kIOReturnSuccess) MarvellW8897MlanHost::acceptedPeer(task.context,initial);
#endif
    return rc;
}

IOReturn OrchardPeerOwner::finishCreation(IO80211SkywalkInterface *sender,Creation &op,
                                         apple80211_virt_if_create_data *original) {
    auto *c=task.controller;
    if (!c || __atomic_load_n(&c->radioState,__ATOMIC_ACQUIRE)!=1) return kIOReturnNotReady;
#ifdef ORCHARD_PEER_STANDBY
    if (task.namedByFamily && !claimed) return kIOReturnNotReady;
#endif
    // On the station gate, pin the actual permission bytes for the duration
    // of this operation, not the earlier capability query.
    uint8_t country[2],channels[166];
    __builtin_memcpy(country,c->countryPlan.country,sizeof(country));
    __builtin_memcpy(channels,c->countryPlan.channels,sizeof(channels));
    const auto stillAllowed=[&]() {
        return __atomic_load_n(&c->radioState,__ATOMIC_ACQUIRE)==1 &&
            !__builtin_memcmp(country,c->countryPlan.country,sizeof(country)) &&
            !__builtin_memcmp(channels,c->countryPlan.channels,sizeof(channels));
    };
    {
        Guard guard(busy);
        orchard_peer_registration fresh{};
        if (!guard || claimed || stage!=Stage::checking || task.writer || !valid() ||
            !orchard::wifi::eligiblePeer(initial.channel,country,channels) ||
            task.controller!=card || task.context!=host || task.token!=generation ||
            accepts!=ownsCreation || callbacks.call!=&task.call ||
            !callbacks.paired || !callbacks.paired(host,initial) ||
            !MarvellW8897MlanHost::readPeer(host,generation,true,fresh) ||
            !orchard_registration_renewed(&initial,&fresh,bound) ||
            !orchard_registration_same(&op.link,&fresh) || op.link.sampled_ns!=fresh.sampled_ns ||
            !valid() || !creating(timeNS()) || !stillAllowed()) return kIOReturnNotReady;
    }
    // Let the station's typed setter enforce its own radio/command policy.
    // The owner still checks the registration twice and compares all input
    // bytes immediately before commit. No external address is admitted.
    task.command=op.body;
    task.writer=current_thread();
    const auto result=original ? create(sender,&task.command) :
        task.controller->wifi->setVIRTUAL_IF_CREATE(&task.command);
    task.writer=nullptr;
    Guard guard(busy);
    orchard::wifi::PeerPortReport observed{};
    if (guard && result==kIOReturnSuccess && claimed && !stopping() &&
        !__builtin_memcmp(&op.body,&task.command,__builtin_offsetof(apple80211_virt_if_create_data,bsd_name)) &&
        !__builtin_memcmp(assigned.name,task.command.bsd_name,sizeof(assigned.name)) &&
        matches(observed) && callbacks.paired && callbacks.paired(host,initial) && valid() &&
        creating(timeNS()) && stillAllowed() &&
        (!original || !__builtin_memcmp(original,&op.body,sizeof(*original)))
#ifdef ORCHARD_CONTROLLER_PEER
        && (!original || (associateController() && valid() && creating(timeNS()) && stillAllowed() &&
                           !__builtin_memcmp(original,&op.body,sizeof(*original))))
#endif
        ) {
        // No callback after this comparison. Only the name leaves our
        // private buffer, never the caller's version, address or role.
        auto &destination=original ? *original : op.body;
        port->allowOutput();
        __builtin_memcpy(destination.bsd_name,task.command.bsd_name,sizeof(destination.bsd_name));
        op.returned=true;
#ifdef ORCHARD_PEER_STATION
        task.namedByFamily=original!=nullptr;
#endif
    } else if (!guard || result==kIOReturnSuccess || claimed) {
        // An ambiguous commit cannot be repeated or used for another operation.
        __atomic_store_n(&closing,true,__ATOMIC_RELEASE);
    }
    task.command={};
    return result==kIOReturnSuccess && !op.returned ? kIOReturnNotReady : result;
}
