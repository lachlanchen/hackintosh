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
              APPLE80211_IOC_AWDL_PRESENCE_MODE==136 &&
              APPLE80211_IOC_AWDL_OOB_REQUEST==OrchardIndicationFormat::immediate &&
              APPLE80211_IOC_AWDL_OOB_AUTO_REQUEST==OrchardIndicationFormat::scheduled);

bool OrchardPeerInterface::current() const {
    return queue && queue->inGate() && !closed && card && !card->isInactive() &&
        !isInactive() && card->getWorkQueue()==queue && !card->isCommandProhibited(0) &&
        ops.current && ops.current(card,binding);
}

bool OrchardPeerInterface::configure(IO80211Controller *owner,const orchard_peer_registration &r,
                                     OrchardPeerCallbacks callbacks) {
    if (!owner || card || closed || !orchard_registration_valid(&r) ||
        !callbacks.current || !callbacks.call || !callbacks.host ||
        !callbacks.reply || !callbacks.change || !callbacks.output) return false;
    auto work=owner->getWorkQueue();
    if (!work || !work->inGate() || owner->isInactive() || owner->isCommandProhibited(0) ||
        !callbacks.current(owner,r)) return false;
#ifdef ORCHARD_PEER_STANDBY
    binding=r;
    return initializePort(owner,work,callbacks);
}

bool OrchardPeerInterface::configureStandby(IO80211Controller *owner,const orchard_peer_standby &s,
                                           OrchardPeerCallbacks callbacks) {
    if (!owner || card || closed || !orchard_standby_valid(&s) || !callbacks.standby ||
        !callbacks.current || !callbacks.call || !callbacks.host || !callbacks.paired ||
        !callbacks.reply || !callbacks.change || !callbacks.output) return false;
    auto work=owner->getWorkQueue();
    if (!work || !work->inGate() || owner->isInactive() || owner->isCommandProhibited(0) ||
        !callbacks.standby(owner,s,nullptr)) return false;
    standby=s;
    return initializePort(owner,work,callbacks);
}

bool OrchardPeerInterface::initializePort(IO80211Controller *owner,IO80211WorkQueue *work,
                                          OrchardPeerCallbacks callbacks) {
#endif
    owner->retain();
    work->retain();
    queue=work;
    card=owner;
#ifndef ORCHARD_PEER_STANDBY
    binding=r;
#endif
    ops=callbacks;
    ether_addr address{};
    static_assert(sizeof(address)==6);
#ifdef ORCHARD_PEER_STANDBY
    const auto *local=portAddress(1);
#else
    const auto *local=r.local[1];
#endif
    __builtin_memcpy(&address,local,6);
    if (!IO80211AWDLProtocol::init(card,&address,APPLE80211_VIF_AWDL,"awdl") ||
        !attachmentCurrent() ||
#ifndef ORCHARD_PEER_START
        getController()!=card ||
#endif
        getInterfaceRole()!=APPLE80211_VIF_AWDL ||
        __builtin_memcmp(&address,local,6)) {
        closed=true;
        return false;
    }
    return true;
}

bool OrchardPeerInterface::inspect(IO80211SkywalkInterface *station,
                                   orchard::wifi::PeerPortReport &out) {
    orchard::wifi::PeerPortReport result{};
#ifdef ORCHARD_PEER_STANDBY
    orchard_peer_standby live{};
#endif
    if (!attachmentCurrent() || !orchard::wifi::inspectPeer(card,station,this,result) ||
#ifdef ORCHARD_PEER_STANDBY
        !(standby.adapter && !binding.adapter ?
          ops.standby(card,standby,&live) && result.matchesAddress(live.local) : result.matches(binding)) ||
#else
        !result.matches(binding) ||
#endif
        !attachmentCurrent()) return false;
    out=result;
    return true;
}

void OrchardPeerInterface::free() {
    closed=true;
    clearTemplates();
    OSSafeReleaseNULL(queue);
    OSSafeReleaseNULL(card);
    IO80211AWDLProtocol::free();
}

IOReturn OrchardPeerInterface::setMacAddress(ether_addr &address) {
    // Only acknowledge the address separately read back from firmware.
    // Changing an address would invalidate the identity and open queues.
    if (!attachmentCurrent()) return kIOReturnNotReady;
    return __builtin_memcmp(&address,portAddress(1),6) ? kIOReturnUnsupported : kIOReturnSuccess;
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

#include "PeerReceipt.inc"
