// SPDX-License-Identifier: GPL-2.0-only
#include "PeerVirtual.hpp"

// This object has no matching personality or user client. The controller
// owns registration, BSD lifetime, transport and final detach.
OSDefineMetaClassAndStructors(OrchardPeerInterface, OrchardPeerBase)

bool OrchardPeerInterface::current() const {
    return queue && queue->inGate() && !closed && card && !card->isInactive() &&
        !isInactive() && card->getWorkQueue()==queue && !card->isCommandProhibited(0) &&
        ops.current && ops.current(card,binding);
}

bool OrchardPeerInterface::configure(IO80211Controller *owner,const orchard_peer_registration &r,
                                     OrchardPeerCallbacks callbacks) {
    if (!owner || card || closed || !orchard_registration_valid(&r) ||
        !callbacks.current || !callbacks.envelope || !callbacks.read || !callbacks.update) return false;
    auto work=owner->getWorkQueue();
    if (!work || !work->inGate() || owner->isInactive() || owner->isCommandProhibited(0) ||
        !callbacks.current(owner,r)) return false;
    owner->retain();
    work->retain();
    queue=work;
    card=owner;
    binding=r;
    ops=callbacks;
    ether_addr address{};
    static_assert(sizeof(address)==6);
    __builtin_memcpy(&address,r.local[1],6);
    if (!IO80211AWDLProtocol::init(card,&address,APPLE80211_VIF_AWDL,"awdl") ||
        !current() || getController()!=card || getInterfaceRole()!=APPLE80211_VIF_AWDL ||
        __builtin_memcmp(&address,r.local[1],6)) {
        closed=true;
        return false;
    }
    return true;
}

bool OrchardPeerInterface::inspect(IO80211SkywalkInterface *station,
                                   orchard::wifi::PeerPortReport &out) {
    orchard::wifi::PeerPortReport result{};
    if (!current() || !orchard::wifi::inspectPeer(card,station,this,result) ||
        !result.matches(binding) || !current()) return false;
    out=result;
    return true;
}

bool OrchardPeerInterface::withdraw() {
    if (!queue || !queue->inGate()) return false;
    closed=true;
    return true;
}

void OrchardPeerInterface::free() {
    closed=true;
    OSSafeReleaseNULL(queue);
    OSSafeReleaseNULL(card);
    IO80211AWDLProtocol::free();
}

IOReturn OrchardPeerInterface::setMacAddress(ether_addr &address) {
    // Only acknowledge the address separately read back from firmware.
    // Changing an address would invalidate the identity and open queues.
    if (!current()) return kIOReturnNotReady;
    return __builtin_memcmp(&address,binding.local[1],6) ? kIOReturnUnsupported : kIOReturnSuccess;
}

bool OrchardPeerInterface::matchesEnvelope(orchard_sync_key key,const void *p,unsigned n) const {
    return current() && ops.envelope(card,key,p,n,false) && current();
}

bool OrchardPeerInterface::matchesOutput(orchard_sync_key key,void *p,unsigned n) const {
    return current() && ops.envelope(card,key,p,n,true) && current();
}

bool OrchardPeerInterface::readSync(orchard_sync_key key,orchard_sync_request &response) {
    return current() && ops.read(card,key,response) && current();
}

IOReturn OrchardPeerInterface::commitSync(const orchard_sync_request &request) {
    if (!current()) return kIOReturnNotReady;
    // Forward a zero count too: an invalid update retires the agreement.
    const IOReturn status=ops.update(card,request);
    return current() ? status : kIOReturnNotReady;
}
