// SPDX-License-Identifier: GPL-2.0-only
#include "PeerVirtual.hpp"
#include "PeerInvoke.hpp"

// This object has no matching personality or user client. The controller
// owns registration, BSD lifetime, transport and final detach.
OSDefineMetaClassAndStructors(OrchardPeerInterface, OrchardPeerBase)

// Normalized x86-64 kernel metadata only. Neither the request struct nor
// the target SDK's SIOC constants authorize access to a payload.
static_assert(sizeof(apple80211req)==40 && __builtin_offsetof(apple80211req,req_type)==16 &&
              __builtin_offsetof(apple80211req,req_len)==24 && __builtin_offsetof(apple80211req,req_data)==32);
static_assert(APPLE80211_IOC_VIRTUAL_IF_CREATE==94 && APPLE80211_IOC_AWDL_SYNC_PARAMS==116 &&
              APPLE80211_IOC_AWDL_SYNC_ENABLED==117 &&
              APPLE80211_IOC_AWDL_SYNCHRONIZATION_CHANNEL_SEQUENCE==129 &&
              APPLE80211_IOC_AWDL_MASTER_CHANNEL==132 && APPLE80211_IOC_AWDL_SYNC_STATE==134 &&
              APPLE80211_IOC_AWDL_PRESENCE_MODE==136);

bool OrchardPeerInterface::current() const {
    return queue && queue->inGate() && !closed && card && !card->isInactive() &&
        !isInactive() && card->getWorkQueue()==queue && !card->isCommandProhibited(0) &&
        ops.current && ops.current(card,binding);
}

bool OrchardPeerInterface::configure(IO80211Controller *owner,const orchard_peer_registration &r,
                                     OrchardPeerCallbacks callbacks) {
    if (!owner || card || closed || !orchard_registration_valid(&r) ||
        !callbacks.current || !callbacks.call || !callbacks.host ||
        !callbacks.reply || !callbacks.change) return false;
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
    if (!closed && ops.call) ops.call->cancel();
    if (!closed && ops.change && ops.host) {
        uint64_t none=0;
        ops.change(ops.host,binding,false,none,nullptr);
    }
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

IOReturn OrchardPeerInterface::invokeTiming(orchard_sync_request &record,bool write) {
    if (!record.count || record.count!=orchard_sync_size(record.key) || !current())
        return kIOReturnNotReady;
    return orchard_peer_invoke(*this,record.key,record.bytes,write);
}

bool OrchardPeerInterface::permitted(orchard_sync_key key) {
    int command;
    switch (key) {
    case OrchardSyncEnable: command=APPLE80211_IOC_AWDL_SYNC_ENABLED; break;
    case OrchardSyncParams: command=APPLE80211_IOC_AWDL_SYNC_PARAMS; break;
    case OrchardSyncState: command=APPLE80211_IOC_AWDL_SYNC_STATE; break;
    case OrchardSyncPresence: command=APPLE80211_IOC_AWDL_PRESENCE_MODE; break;
    case OrchardSyncChannel: command=APPLE80211_IOC_AWDL_MASTER_CHANNEL; break;
    case OrchardSyncSequence: command=APPLE80211_IOC_AWDL_SYNCHRONIZATION_CHANNEL_SEQUENCE; break;
    default: return false;
    }
    return current() && !isCommandProhibited(command) && current();
}

bool OrchardPeerInterface::matchesEnvelope(orchard_sync_key key,const void *p,unsigned n,
                                            OrchardPeerCall::Receipt &proof) {
    return permitted(key) && ops.call->match(card,binding,OrchardPeerCall::Use::confirm,key,p,n,proof);
}

bool OrchardPeerInterface::matchesOutput(orchard_sync_key key,void *p,unsigned n,OrchardPeerCall::Receipt &proof) {
    return permitted(key) && ops.call->match(card,binding,OrchardPeerCall::Use::reply,key,p,n,proof);
}

bool OrchardPeerInterface::readSync(orchard_sync_key key,uint64_t &serial,orchard_sync_request *response) {
    return permitted(key) && ops.reply(ops.host,binding,key,serial,response) &&
        (response ? permitted(key) : !closed);
}

IOReturn OrchardPeerInterface::commitSync(const orchard_sync_request &request,
                                          const OrchardPeerCall::Receipt &proof) {
    if (!queue || !queue->inGate() || closed || !ops.change || !ops.host) return kIOReturnNotReady;
    uint64_t ticket=proof.ticket();
    const bool valid=request.count && ticket;
    if (valid && permitted(request.key) && proof.current() &&
        ops.change(ops.host,binding,false,ticket,&request) && permitted(request.key) &&
        ticket==proof.ticket() && proof.consume())
        return kIOReturnSuccess;
    if (!closed) ops.change(ops.host,binding,false,ticket,nullptr);
    return valid ? kIOReturnNotReady : kIOReturnBadArgument;
}
