// SPDX-License-Identifier: GPL-2.0-only
#if !defined(ORCHARD_CONTROLLER_PEER) || !defined(ORCHARD_PEER_TURNS) || !defined(ORCHARD_PEER_STATION)
#error "Standby needs pinned Apple claim turns on the private station"
#endif

bool OrchardPeerOwner::currentStandby(IO80211Controller *source,const orchard_peer_standby &s,
                                     orchard_peer_standby *out) {
    auto *work=source ? source->getWorkQueue() : nullptr;
    if (!work || !work->inGate()) return false;
    auto &o=static_cast<MarvellW8897Controller *>(source)->peerOwner;
    if (o.card!=source || !o.inactivePort() || !orchard_standby_same(&o.park.seed,&s) || !o.valid())
        return false;
    if (out) {
        // Keep the startup slots immutable. Only the gated station can
        // supply a later address, after its SET/GET both completed.
        auto live=s;
        if (!o.card->wifi->peerStationAddress(s.local[0],live.local[0]) ||
            !orchard_standby_valid(&live) || !o.valid()) return false;
        *out=live;
    }
    return true;
}

#ifdef ORCHARD_PEER_IDLE_QUERY
#ifdef ORCHARD_PEER_INTENT
// Only inside the Wi-Fi gate, holding both owner guards. A connected
// station has its original held token; a pre-join CREATE already consumed
// the offer. The host commits the timestamp exactly once, even on retry.
__attribute__((noinline)) bool OrchardPeerOwner::listenStandby() {
    namespace Host=MarvellW8897MlanHost;
    return task.last==Advance::parked && !task.token && !claimed && inactivePort() &&
        task.context==host && task.controller==card && task.infra==station &&
        Host::canRequestPeer(host,true) && !stopping() && Host::requestPeer(host,true);
}
#endif
bool OrchardPeerOwner::idleStandby(IO80211Controller *source,IO80211SkywalkInterface *sender,uint32_t events) {
    auto *queue=source ? source->getWorkQueue() : nullptr;
    if (!queue || !queue->inGate() || !sender || !current_thread()) return false;
    auto &o=static_cast<MarvellW8897Controller *>(source)->peerOwner;
#ifdef ORCHARD_PEER_FOLLOW
    // Management input can synchronously return through the typed Apple
    // methods. Only allow preferences on the same already-held gate.
    if (o.delivering && o.delivering==current_thread()) {
        if (events&~0x7fffu || !o.task.namedByFamily || o.task.writer || o.pending ||
            o.peer!=sender || o.card!=source || o.task.last!=Advance::renewing ||
            o.cache.phase!=Cache::current || o.cache.standby || !o.canDispatch() ||
            !MarvellW8897MlanHost::peerSyncIdle(o.host,o.initial) || !o.valid()) return false;
        if (events) __atomic_fetch_or(&o.preferences,events,__ATOMIC_RELAXED);
        return true;
    }
#endif
    Guard running(o.task.worker);
    if (!running || !o.task.namedByFamily || o.task.writer) return false;
    Guard guard(o.busy);
    if (!guard || o.pending || o.card!=source || o.peer!=sender ||
        o.cache.phase!=Cache::current || !o.controllerCurrent()) return false;
    const bool idle=o.task.last==Advance::parked ?
        o.stage==Stage::parked && o.cache.standby && o.cacheMatches(0,false,true) &&
            o.checkStandby(0) && !o.stopping() :
        o.task.last==Advance::renewing && o.canDispatch() && !o.cache.standby &&
        o.task.token==o.generation && o.task.controller==o.card && o.task.context==o.host &&
        o.initial.channel && o.cacheMatches(o.initial.channel) &&
        o.checkedChannel(o.station)==o.initial.channel &&
        MarvellW8897MlanHost::peerSyncIdle(o.host,o.initial) && o.valid();
#ifdef ORCHARD_PEER_SETUP
#ifdef ORCHARD_PEER_INTENT
    if (events==OrchardPeerSetup::listenOnce) return idle && o.listenStandby();
    if (events&~0x7fffu) return false;
#endif
    if (idle && events) __atomic_fetch_or(&o.preferences,events,__ATOMIC_RELAXED);
#else
    (void)events;
#endif
    return idle;
}
#endif

// Wi-Fi gate and owner guard held. The DOWN attachment does not carry a
// link. Only an actual host completion can promote the original port.
bool OrchardPeerOwner::checkStandby(uint64_t token) {
    orchard::wifi::PeerPortReport seen{};
    orchard_peer_standby live{};
    if (stage!=Stage::parked || !inactivePort() || claimed || !network ||
        task.controller!=card || task.infra!=station || task.context!=host || task.token!=token ||
        !valid() || !port || port->isInactive() || !port->published() ||
        !peer || peer->isInactive() || port->getProvider()!=peer || peer->binding.adapter ||
        !orchard_standby_same(&peer->standby,&park.seed) || !peer->inspect(station,seen) ||
        !currentStandby(card,park.seed,&live) || !seen.matchesAddress(live.local) ||
        seen.station!=assigned.station || seen.peer!=assigned.peer ||
        seen.stationIndex!=assigned.stationIndex || seen.peerIndex!=assigned.peerIndex ||
        seen.unit!=assigned.unit || !valid()) return false;
    if (!token) return true;

    orchard_peer_registration join{};
    if (token>UINT32_MAX || !MarvellW8897MlanHost::readPeer(host,token,false,join) ||
        join.probe!=token || !orchard_standby_join(&live,&join) ||
        !orchard::wifi::eligiblePeer(join.channel,card->countryPlan.country,card->countryPlan.channels) ||
        !MarvellW8897MlanHost::stationPeerCurrent(host,join) || !valid()) return false;
    const auto stamp=timeNS();
    if (stamp<park.created || stamp<join.sampled_ns || stamp-join.requested_ns>=100000000) return false;
    // The Wi-Fi gate excludes protocol callbacks. The immutable startup
    // addresses remain valid for the off-gate BSD thread. The output gate
    // is still CLOSED until the second readback and a typed family claim.
    park.associated=live;
    generation=token;
    initial=peer->binding=join;
    bound=stamp;
    if (!valid() || !matches(seen) || !creating(timeNS())) return false;
    stage=Stage::observed;
    return true;
}

// A previously offered slot can remain visible while the second read
// completes. This path never returns a channel or enables a transport.
bool OrchardPeerOwner::standbyAvailable(IO80211SkywalkInterface *sender) {
    if (!sender || sender!=station || !cache.standby || !park.created || stopping()) return false;
    if (stage==Stage::parked) return checkStandby(0);
    orchard::wifi::PeerPortReport seen{};
    return stage==Stage::checking && task.token==generation && task.controller==card &&
        orchard_standby_join(&park.associated,&initial) && (claimed || creating(timeNS())) &&
        matches(seen) && (claimed || creating(timeNS()));
}

// Only the normalized station callback can request a DOWN port. Never
// accept a MAC change, invent a name, or retain the caller's buffer.
IOReturn OrchardPeerOwner::typedStandby(IO80211SkywalkInterface *sender,
                                       apple80211_virt_if_create_data &request) {
#ifdef ORCHARD_PEER_DEMAND
    Guard running(task.worker);
    return nameStandby(sender,request,false,running);
}

IOReturn OrchardPeerOwner::nameStandby(IO80211SkywalkInterface *sender,
                                      apple80211_virt_if_create_data &request,bool joined,const Guard &running) {
#endif
    note(CreationBit::entered);
    auto refuse=[&](CreationBit bit) {
        note(bit);
        return kIOReturnNotReady;
    };
#ifndef ORCHARD_PEER_DEMAND
    Guard running(task.worker);
#endif
    if (!running || !sender || sender!=task.infra || &request==&task.command || !task.wifi ||
        !task.wifi->inGate() || !current_thread() || task.last!=Advance::parked || task.writer)
        return refuse(CreationBit::notReady);
    const auto original=request;
    if (original.role!=APPLE80211_VIF_AWDL) {
        note(CreationBit::otherRole);
        return kIOReturnUnsupported;
    }
    Guard guard(busy);
    if (!guard || claimed || cache.phase!=Cache::current || !standbyAvailable(sender) ||
        !cacheMatches(0,false,true)) return refuse(CreationBit::notReady);
    const uint8_t empty[16]={};
    if (original.version!=APPLE80211_VERSION || original.unk1 ||
        (__builtin_memcmp(original.bsd_name,empty,sizeof(empty)) &&
         (!task.namedByFamily || __builtin_memcmp(original.bsd_name,assigned.name,sizeof(empty)))))
        return refuse(CreationBit::denied);
    if (__builtin_memcmp(original.mac,park.seed.local[1],6)) return refuse(CreationBit::differentAddress);
    if (__builtin_memcmp(&request,&original,sizeof(request))) return refuse(CreationBit::denied);
#ifdef ORCHARD_PEER_DEMAND
    // An UP infrastructure link can still be on an unsupported primary,
    // or finishing an earlier probe. Do not consume a parked port for it.
    if (!task.namedByFamily && !MarvellW8897MlanHost::canRequestPeer(host,joined))
        return refuse(CreationBit::notReady);
#endif
    if ((!task.namedByFamily && !associateController()) || !controllerCurrent() ||
        !cacheMatches(0,false,true) || !standbyAvailable(sender) ||
        !controllerCurrent() || stopping() || __builtin_memcmp(&request,&original,sizeof(request))) {
        endAdmission();
        return refuse(CreationBit::denied);
    }
#ifdef ORCHARD_PEER_DEMAND
    if (!task.namedByFamily &&
#ifdef ORCHARD_PEER_INTENT
        // For a connected station CREATE is a name reservation. Leave
        // the readback budget untouched until the first SET 117.
        !joined &&
#endif
        !MarvellW8897MlanHost::requestPeer(host,joined)) {
        endAdmission();
        return refuse(CreationBit::notReady);
    }
#endif
    task.namedByFamily=true;
    __builtin_memcpy(request.bsd_name,assigned.name,sizeof(assigned.name));
    return kIOReturnSuccess;
}

// Reporting a BSD name during startup is not evidence of a live pair.
// Open output once, after both fresh readbacks and the gated cache check.
bool OrchardPeerOwner::activateStandby(unsigned home,bool &waiting) {
    if (!task.namedByFamily || claimed) return true;
    if (!home || cache.phase!=Cache::current || cache.standby ||
        task.last!=Advance::renewing || task.token!=generation || task.controller!=card ||
        !orchard_standby_join(&park.associated,&initial) || !controllerCurrent() ||
        checkedChannel(station)!=home || !creating(timeNS()) || !valid()) return false;
    claimed=true;
    port->allowOutput();
    note(CreationBit::nameReturned);
    MarvellW8897MlanHost::acceptedPeer(host,initial);
    waiting=false;
    return true;
}
