// SPDX-License-Identifier: GPL-2.0-only
#if !defined(ORCHARD_PEER_STATION) || !defined(ORCHARD_PEER_TURNS) || !defined(ORCHARD_CONTROLLER_PEER)
#error "Only the isolated station with serialized Apple claims"
#endif
#ifdef KERNEL
extern "C" IO80211VirtualInterface *orchardGetAwdl(IO80211Controller *)
    __asm__("__ZN17IO80211Controller16getAwdlInterfaceEv");
extern "C" void orchardSetAwdl(IO80211Controller *,IO80211VirtualInterface *)
    __asm__("__ZN17IO80211Controller16setAwdlInterfaceEP23IO80211VirtualInterface");
#endif

// The 24G720 controller reference is not a retain. Only the gate may
// publish it, after a real family claim, with the original peer pinned.
bool OrchardPeerOwner::controllerCurrent() const {
    using Ref=Task::Reference;
    return (task.reference==Ref::installed || task.reference==Ref::observed) &&
        queue && queue->inGate() && card && card->getWorkQueue()==queue &&
        peer && orchardGetAwdl(card)==peer;
}

bool OrchardPeerOwner::associateController() {
    using Ref=Task::Reference;
    if (task.reference!=Ref::none || task.namedByFamily ||
#ifdef ORCHARD_PEER_STANDBY
        (!(claimed && stage==Stage::checking) &&
            !(!claimed && stage==Stage::parked && cache.phase==Cache::current && standbyAvailable(station))) ||
#else
        !claimed || stage!=Stage::checking ||
#endif
        !valid() || !peer || !port || !port->published() ||
        peer->getController()!=card || peer->getInterfaceRole()!=APPLE80211_VIF_AWDL) return false;
    auto existing=orchardGetAwdl(card);
    if (existing && existing!=peer) return false;
    if (existing) task.reference=Ref::observed;
    else {
        task.reference=Ref::installed;
        orchardSetAwdl(card,peer);
    }
    return controllerCurrent();
}

bool OrchardPeerOwner::unpublishController() {
    using Ref=Task::Reference;
    if (task.reference==Ref::none || task.reference==Ref::released) return true;
    if (!card || !peer || !queue || !queue->inGate() || card->getWorkQueue()!=queue) return false;
    // Only clear our own assignment. If the family installed it, wait for
    // its detach at retirement. Never repeat an inconclusive clear.
    if (task.reference==Ref::observed) return true;
    if (orchardGetAwdl(card)==peer) {
        if (task.reference!=Ref::installed) return false;
        task.reference=Ref::clearing;
        orchardSetAwdl(card,nullptr);
        if (orchardGetAwdl(card)==peer) return false;
    }
    task.reference=Ref::released;
    return true;
}
