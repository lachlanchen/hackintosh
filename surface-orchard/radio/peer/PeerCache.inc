// SPDX-License-Identifier: GPL-2.0-only
// Only the isolated 24G720 controller. Use the family's own loader and
// bit reader; never address the cache, reset the interface or set OS flags.
#ifdef KERNEL
extern "C" void orchardLoadCard(IO80211Controller *,IO80211SkywalkInterface *)
    __asm__("__ZN17IO80211Controller20loadCardCapabilitiesEP23IO80211SkywalkInterface");
extern "C" bool orchardHasCard(IO80211Controller *,uint32_t)
    __asm__("__ZN17IO80211Controller21isCardCapabilitiesSetE26apple80211_card_capability");
#endif

// Calls into the controller are synchronous and may reenter the getter.
// Keep busy through the call, accepting only the original gated callback.
#ifdef ORCHARD_PEER_STANDBY
unsigned OrchardPeerOwner::advertisedChannel(IO80211SkywalkInterface *sender,bool *standby) {
    if (standby) *standby=false;
    if (cache.phase==Cache::current && cache.standby) {
        Guard guard(busy);
        if (guard && standby) *standby=standbyAvailable(sender);
        return 0;
    }
#else
unsigned OrchardPeerOwner::advertisedChannel(IO80211SkywalkInterface *sender) {
#endif
    if (stopping()) return 0;
    if (cache.phase==Cache::current) return peerChannel(sender);
    if (cache.phase!=Cache::offering) return 0;
    if (cache.answered || !cache.caller || cache.caller!=current_thread() || sender!=station ||
        !queue || !queue->inGate() || queue->onThread()) {
        cache.duplicate=true;
        return 0;
    }
    cache.answered=true;
#ifdef ORCHARD_PEER_STANDBY
    if (cache.standby) {
        if (standby) *standby=standbyAvailable(sender);
        return 0;
    }
#endif
    return checkedChannel(sender);
}

#ifdef ORCHARD_PEER_STANDBY
bool OrchardPeerOwner::cacheMatches(unsigned home,bool retiring,bool standby) {
#else
bool OrchardPeerOwner::cacheMatches(unsigned home,bool retiring) {
#endif
    uint8_t expected[19]{};
    orchard::wifi::stationCapabilities(expected);
#ifdef ORCHARD_PEER_STANDBY
    if (standby) {
        if (home || retiring || !orchard::wifi::peerBandAllowed(card->countryPlan.country,
                                                               card->countryPlan.channels)) return false;
        expected[4]|=1;
    }
    const bool five=!cache.standby && initial.channel && initial.channel!=6;
#endif
    if (home) {
        if (!orchard::wifi::eligiblePeer(home,card->countryPlan.country,card->countryPlan.channels)) return false;
        orchard::wifi::addPeerCapability(home,card->countryPlan.country,card->countryPlan.channels,expected);
    }
    for (unsigned bit=0;bit<sizeof(expected)*8;++bit) {
        // Only clear bits this particular offer could have added.
#ifdef ORCHARD_PEER_STANDBY
        if (retiring && (bit==32 || (bit==29 && five))) continue;
#else
        if (retiring && (bit==32 || (bit==29 && initial.channel!=6))) continue;
#endif
        if (orchardHasCard(card,bit)!=bool(expected[bit/8]&(1u<<(bit%8)))) return false;
    }
    return true;
}

// The firmware work is already queued. Missing evidence can only wait
// within the original deadline; this turn must never ask for a renewal.
bool OrchardPeerOwner::publishCapabilities(bool &waiting) {
    Guard guard(busy);
#ifdef ORCHARD_PEER_STANDBY
    if (!guard || !valid() || queue->onThread() || !current_thread()) return false;
    const bool parked=stage==Stage::parked;
    unsigned home=0;
    waiting=!claimed;
    if (parked) {
        if (!checkStandby(0)) return false;
        if (cache.phase==Cache::current)
            return cache.standby && cacheMatches(0,false,true) && standbyAvailable(station);
        if (cache.phase!=Cache::idle || !cacheMatches(0) || !valid()) return false;
        cache.standby=true;
    } else {
        if (stage!=Stage::checking || (!claimed && !creating(timeNS()))) return false;
        home=checkedChannel(station);
        if (cache.phase==Cache::current && cache.standby) {
            // Compare the entire original answer before upgrading it. An
            // idle claim never owned bit 29. Do not erase a foreign change.
            if (!cacheMatches(0,false,true) || !standbyAvailable(station)) return false;
            if (!home) return waiting && creating(timeNS());
            cache.standby=false;
            if (home==6) return cacheMatches(home) && valid() && activateStandby(home,waiting);
        } else {
            if (cache.phase==Cache::current) return home && cacheMatches(home) && valid();
            if (cache.phase!=Cache::idle) return false;
            if (!home) return waiting && creating(timeNS()) && valid();
            if (!cacheMatches(0) || !valid()) return false;
        }
    }
#else
    if (!guard || stage!=Stage::checking || !valid() || queue->onThread() || !current_thread() ||
        (!claimed && !creating(timeNS()))) return false;
    waiting=!claimed;
    const unsigned home=checkedChannel(station);
    if (cache.phase==Cache::current) return home && cacheMatches(home) && valid();
    if (cache.phase!=Cache::idle) return false;
    if (!home) return waiting && creating(timeNS()) && valid();
    if (!cacheMatches(0) || !valid()) return false;
#endif
    cache.phase=Cache::offering;
    cache.caller=current_thread();
    cache.answered=cache.duplicate=false;
    orchardLoadCard(card,station);
    cache.caller=nullptr;
    cache.phase=Cache::current;
    if (cache.answered && !cache.duplicate && valid() &&
#ifdef ORCHARD_PEER_STANDBY
        (parked ? cacheMatches(0,false,true) && standbyAvailable(station) :
                  cacheMatches(home) && checkedChannel(station)==home)) {
#else
        cacheMatches(home) && checkedChannel(station)==home) {
#endif
#ifdef ORCHARD_PEER_DEMAND
        if (parked && !MarvellW8897MlanHost::offerPeer(host)) {
            endAdmission();
            (void)withdrawCapabilities();
            return false;
        }
#endif
        note(CreationBit::offered);
#ifdef ORCHARD_PEER_STANDBY
        if (!parked && !activateStandby(home,waiting)) {
            endAdmission();
            return false;
        }
#endif
        return true;
    }
    endAdmission();
    (void)withdrawCapabilities();
    return false;
}

// Called while closing, with busy held. A loader may source its answer
// elsewhere. Read back both bits; an uncertain result cannot cause a
// second load. An inactive controller no longer has a cache consumer.
bool OrchardPeerOwner::withdrawCapabilities() {
    if (cache.phase==Cache::idle) return true;
    if (!card || !queue || !queue->inGate() || !stopping()) return false;
    if (card->isInactive() || !station || station!=card->wifi || station->isInactive()) {
        // The old station is gone. Never reload through its successor
        // or wait for the vanished interface to answer a getter.
        cache.phase=Cache::unconfirmed;
        return true;
    }
    if (!orchardHasCard(card,32) && !orchardHasCard(card,29)) {
        cache.phase=Cache::idle;
        return true;
    }
    if (cache.phase!=Cache::current || queue->onThread() || !current_thread() ||
        card->getWorkQueue()!=queue || station->getController()!=card ||
        card->isCommandProhibited(0)) return false;
    if (!cacheMatches(0,true)) {
        cache.phase=Cache::unconfirmed;
        return false;
    }
    cache.phase=Cache::withdrawing;
    orchardLoadCard(card,station);
    const bool clean=cacheMatches(0);
    cache.phase=clean ? Cache::idle : Cache::unconfirmed;
    return clean;
}
