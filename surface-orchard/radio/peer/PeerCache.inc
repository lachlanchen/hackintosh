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
unsigned OrchardPeerOwner::advertisedChannel(IO80211SkywalkInterface *sender) {
    if (stopping()) return 0;
    if (cache.phase==Cache::current) return peerChannel(sender);
    if (cache.phase!=Cache::offering) return 0;
    if (cache.answered || !cache.caller || cache.caller!=current_thread() || sender!=station ||
        !queue || !queue->inGate() || queue->onThread()) {
        cache.duplicate=true;
        return 0;
    }
    cache.answered=true;
    return checkedChannel(sender);
}

bool OrchardPeerOwner::cacheMatches(unsigned home,bool retiring) {
    uint8_t expected[19]{};
    orchard::wifi::stationCapabilities(expected);
    if (home) {
        if (!orchard::wifi::eligiblePeer(home,card->countryPlan.country,card->countryPlan.channels)) return false;
        orchard::wifi::addPeerCapability(home,card->countryPlan.country,card->countryPlan.channels,expected);
    }
    for (unsigned bit=0;bit<sizeof(expected)*8;++bit) {
        // Only clear bits this particular offer could have added.
        if (retiring && (bit==32 || (bit==29 && initial.channel!=6))) continue;
        if (orchardHasCard(card,bit)!=bool(expected[bit/8]&(1u<<(bit%8)))) return false;
    }
    return true;
}

// The firmware work is already queued. Missing evidence can only wait
// within the original deadline; this turn must never ask for a renewal.
bool OrchardPeerOwner::publishCapabilities(bool &waiting) {
    Guard guard(busy);
    if (!guard || stage!=Stage::checking || !valid() || queue->onThread() || !current_thread() ||
        (!claimed && !creating(timeNS()))) return false;
    waiting=!claimed;
    const unsigned home=checkedChannel(station);
    if (cache.phase==Cache::current) return home && cacheMatches(home) && valid();
    if (cache.phase!=Cache::idle) return false;
    if (!home) return waiting && creating(timeNS()) && valid();
    if (!cacheMatches(0) || !valid()) return false;
    cache.phase=Cache::offering;
    cache.caller=current_thread();
    cache.answered=cache.duplicate=false;
    orchardLoadCard(card,station);
    cache.caller=nullptr;
    cache.phase=Cache::current;
    if (cache.answered && !cache.duplicate && valid() && cacheMatches(home) &&
        checkedChannel(station)==home) {
        note(CreationBit::offered);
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
