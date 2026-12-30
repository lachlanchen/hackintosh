// SPDX-License-Identifier: GPL-2.0-only
#include "PeerCapability.hpp"
// Also usable by the network worker while it owns busy. Do not touch
// Skywalk or follow mutable MLAN fields outside their respective gates.
bool OrchardPeerOwner::connected() const {
#ifdef ORCHARD_PEER_STANDBY
    if (inactivePort()) {
        orchard_peer_standby live{};
        return !stopping() && card && host && !initial.adapter &&
            __atomic_load_n(&card->radioState,__ATOMIC_ACQUIRE)==1 &&
            MarvellW8897MlanHost::readStandby(host,live) &&
            orchard_standby_same(&park.seed,&live) && !stopping() &&
            __atomic_load_n(&card->radioState,__ATOMIC_ACQUIRE)==1;
    }
#endif
    return !stopping() && card && host && initial.probe==generation &&
        __atomic_load_n(&card->radioState,__ATOMIC_ACQUIRE)==1 &&
        MarvellW8897MlanHost::stationPeerCurrent(host,initial) && !stopping() &&
        __atomic_load_n(&card->radioState,__ATOMIC_ACQUIRE)==1;
}

bool OrchardPeerOwner::valid() const {
    return !stopping() && queue && queue->inGate() && card && !card->isInactive() &&
        card->getWorkQueue()==queue && !card->isCommandProhibited(0) && host && card->fMlanContext==host &&
        station && card->wifi==station && !station->isInactive() && station->getController()==card &&
        station->getInterfaceRole()==1 && station->getBSDInterface() &&
#ifdef ORCHARD_CONTROLLER_PEER
        (!task.namedByFamily || controllerCurrent()) &&
#endif
#ifdef ORCHARD_PEER_STANDBY
        (inactivePort() ? orchard::wifi::peerBandAllowed(card->countryPlan.country,card->countryPlan.channels) :
            orchard::wifi::eligiblePeer(initial.channel,card->countryPlan.country,card->countryPlan.channels)) &&
#else
        orchard::wifi::eligiblePeer(initial.channel,card->countryPlan.country,card->countryPlan.channels) &&
#endif
        connected();
}

// Installed here only for this controller's peer. The interface owns
// its controller reference; the cast reverses the upcast in configure.
bool OrchardPeerOwner::current(IO80211Controller *source,const orchard_peer_registration &r) {
    auto *work=source ? source->getWorkQueue() : nullptr;
    if (!work || !work->inGate()) return false;
    auto &o=static_cast<MarvellW8897Controller *>(source)->peerOwner;
    return o.card==source && r.probe==o.generation && r.sampled_ns==o.initial.sampled_ns &&
        orchard_registration_same(&o.initial,&r) && o.valid();
}

bool OrchardPeerOwner::startSkywalk() {
    using Ether=IOSkywalkEthernetInterface::RegistrationInfo;
    using Net=IOSkywalkNetworkInterface::RegistrationInfo;
    static_assert(sizeof(Net)==sizeof(Ether) && sizeof(Net)==0x130);
    if (!valid()) return false;
    peer=new OrchardPeerInterface;
#ifdef ORCHARD_PEER_STANDBY
    if (!peer || !(inactivePort() ? peer->configureStandby(card,park.seed,callbacks) :
                    peer->configure(card,initial,callbacks)) || !valid()) return false;
#else
    if (!peer || !peer->configure(card,initial,callbacks) || !valid()) return false;
#endif
    reached(Startup::configured);
    attached=peer->attach(card);
    if (!attached || !valid()) return false;
    reached(Startup::attached);
    Ether info{};
    if (!peer->initRegistrationInfo(&info,1,sizeof(info)) || !valid() ||
        peer->getInterfaceRole()!=APPLE80211_VIF_AWDL) return false;
    reached(Startup::registered);
    auto net=peer->mExpansionData;
    auto ether=peer->mExpansionData2;
    if (!net || !ether || net->fRegistrationInfo || ether->fRegistrationInfo) return false;
    auto a=static_cast<Net *>(IOMalloc(sizeof(Net)));
    if (!a) return false;
    auto b=static_cast<Ether *>(IOMalloc(sizeof(Ether)));
    if (!b) { IOFree(a,sizeof(Net)); return false; }
    memcpy(a,&info,sizeof(info));
    *b=info;
    net->fRegistrationInfo=a;
    ether->fRegistrationInfo=b;
    peer->deferBSDAttach(true);
    if (!valid()) return false;
    reached(Startup::allocated);
    started=peer->start(card);
    if (!started || !valid()) return false;
    reached(Startup::started);
    if (peer->getBSDInterface()) return false;
#ifdef ORCHARD_PEER_START
    // 24G720 assigns the Skywalk controller in start(). Check the
    // retained owner and role now, before creating any BSD endpoint.
    if (peer->getController()!=card || peer->getInterfaceRole()!=APPLE80211_VIF_AWDL) return false;
    reached(Startup::verified);
#endif
    port=new OrchardPeerPort;
#ifdef ORCHARD_PEER_EARLY_MAC
    // Use the owner's original publication budget, never a fresh deadline.
    const auto stamp=inactivePort() ? park.created : initial.sampled_ns;
    return port && port->configure(peer,station,stamp) && valid();
#else
    return port && port->configure(peer,station) && valid();
#endif
}

void OrchardPeerOwner::releaseSkywalk() {
    OSSafeReleaseNULL(port);
    // Only an incomplete start needs a manual rollback. IOKit owns
    // stop and detach after a successful start or provider termination.
    if (attached && !started && !peer->isInactive()) peer->detach(card);
    OSSafeReleaseNULL(peer);
    OSSafeReleaseNULL(station);
    card=nullptr;
    queue=nullptr;
    host=nullptr;
    callbacks={};
    accepts=nullptr;
    initial={};
    assigned={};
#ifdef ORCHARD_PEER_STANDBY
    park={};
#endif
    stage=Stage::retired;
}

bool OrchardPeerOwner::prepare(MarvellW8897Controller *controller,uint64_t token,
                               OrchardPeerCall *call,Admission check) {
#ifdef ORCHARD_PEER_STANDBY
    return attachPeer(controller,token,call,check,false);
}

bool OrchardPeerOwner::attachPeer(MarvellW8897Controller *controller,uint64_t token,
                                  OrchardPeerCall *call,Admission check,bool standby) {
#endif
    Guard guard(busy);
    if (!guard || stopping() || stage!=Stage::idle || !controller || &controller->peerOwner!=this ||
#ifndef ORCHARD_PEER_STANDBY
        !token ||
#endif
        token>UINT32_MAX || !call || !check ||
        !controller->getWorkQueue() || !controller->getWorkQueue()->inGate() ||
        !controller->wifi || !controller->fMlanContext) return false;
#ifdef ORCHARD_PEER_STANDBY
    if (standby) {
        if (token || task.controller!=controller || task.context!=controller->fMlanContext ||
            call!=&task.call || check!=ownsCreation ||
            !MarvellW8897MlanHost::readStandby(task.context,park.seed) ||
            !orchard_standby_valid(&park.seed) || !(park.created=timeNS())) return false;
    } else if (!token) return false;
    if (!standby &&
#else
    if (
#endif
        (!MarvellW8897MlanHost::readPeer(controller->fMlanContext,token,false,initial) ||
         !orchard_registration_valid(&initial) || initial.probe!=token)) return false;
    card=controller;
    queue=card->getWorkQueue();
    station=card->wifi;
    station->retain();
    host=card->fMlanContext;
    callbacks={current,call};
    callbacks.host=host;
    callbacks.reply=MarvellW8897MlanHost::replyPeer;
    callbacks.change=MarvellW8897MlanHost::changePeer;
    callbacks.output=MarvellW8897MlanHost::outputPeer;
    callbacks.paired=MarvellW8897MlanHost::inputPeerCurrent;
    callbacks.groups=MarvellW8897MlanHost::groupsPeer;
#ifdef ORCHARD_PEER_STANDBY
    callbacks.standby=currentStandby;
#ifdef ORCHARD_PEER_IDLE_QUERY
    callbacks.idle=idleStandby;
#ifdef ORCHARD_PEER_FOLLOW
    callbacks.selectPeer=MarvellW8897MlanHost::selectPeer;
#ifdef ORCHARD_PEER_REPEAT
    callbacks.repeatPeer=MarvellW8897MlanHost::repeatPeer;
#endif
#endif
#endif
#endif
    generation=token;
    accepts=check;
    reached(Startup::admitted);
    if (!startSkywalk()) {
        if (started) {
            // Never offered to IONetworkController. A partially initialized
            // port cannot be asked to acquire its normal quiesce lock.
            OSSafeReleaseNULL(port);
            stage=Stage::failed;
            endAdmission();
        } else releaseSkywalk();
        return false;
    }
    stage=Stage::staged;
    reached(Startup::port);
    return true;
}

bool OrchardPeerOwner::offer(IONetworkInterface *&out) {
    auto who=__atomic_load_n(&actor,__ATOMIC_ACQUIRE);
    if (!who) return false;
    out=nullptr;
    if (who!=current_thread() || offered || !connected()) return true;
    offered=true;
    port->retain(); // the network factory owns exactly one reference
    out=port;
    return true;
}

bool OrchardPeerOwner::publish() {
    Guard guard(busy);
    if (!guard || stopping() || stage!=Stage::staged || queue->inGate() || queue->onThread() ||
        !current_thread() || card->isCommandProhibited(0) || !connected()) return false;
    stage=Stage::failed;
#ifdef ORCHARD_PEER_STEADY
    // attachInterface(false) deliberately does not register the port. Never
    // enter the factory twice, including on a late shutdown or failed offer.
    if (inactivePort() && !publishing(timeNS())) return false;
    if (network) {
        if (!inactivePort() || !offered || !port || port->isInactive()) return false;
        port->registerService();
        if (card->isCommandProhibited(0) || !connected()) return false;
        stage=Stage::waiting;
        reached(Startup::published);
        return true;
    }
#endif
    IONetworkInterface *out=nullptr;
    __atomic_store_n(&actor,current_thread(),__ATOMIC_RELEASE);
    const bool attachedOK=card->IONetworkController::attachInterface(&out,false);
    __atomic_store_n(&actor,static_cast<thread_t>(nullptr),__ATOMIC_RELEASE);
    if (!offered || !attachedOK || out!=port) return false;
    network=true;
    out->release();
    reached(Startup::network);
    if (card->isCommandProhibited(0) || !connected()) return false;
#ifdef ORCHARD_PEER_STEADY
    if (inactivePort()) {
        stage=Stage::staged;
        return true;
    }
#endif
    port->registerService();
    if (card->isCommandProhibited(0) || !connected()) return false;
    stage=Stage::waiting;
    reached(Startup::published);
    return true;
}

uint64_t OrchardPeerOwner::timeNS() {
    uint64_t ns=0;
    absolutetime_to_nanoseconds(mach_continuous_time(),&ns);
    return ns;
}

bool OrchardPeerOwner::witness() {
    Guard guard(busy);
    if (!guard || stage!=Stage::waiting || !valid() || !port->published() ||
        port->getProvider()!=peer || !peer->inspect(station,assigned))
        return false;
#ifdef ORCHARD_PEER_STANDBY
    if (inactivePort()) {
        orchard_peer_standby live{};
        if (!currentStandby(card,park.seed,&live) || !assigned.matchesAddress(live.local) ||
            !publishing(timeNS()) || !valid()) return false;
        stage=Stage::parked;
        reached(Startup::witnessed);
        return true;
    }
#endif
    if (!assigned.matches(initial)) return false;
    bound=timeNS();
    if (!publishing(bound) || !valid()) return false;
    stage=Stage::observed;
    reached(Startup::witnessed);
    return true;
}

bool OrchardPeerOwner::refresh() {
    Guard guard(busy);
    if (!guard || stopping() || stage!=Stage::observed || queue->inGate() || queue->onThread() ||
        !port->published() || card->isCommandProhibited(0) || !connected()) return false;
    stage=Stage::failed;
    if (!creating(timeNS()) || !MarvellW8897MlanHost::renewPeer(host,generation,bound) ||
        !connected() || !creating(timeNS())) return false;
    stage=Stage::checking;
    return true;
}

#ifdef ORCHARD_CONTROLLER_PEER
#include "PeerControllerReference.inc"
#endif
#ifdef ORCHARD_PEER_STANDBY
#include "PeerStandby.inc"
#endif

bool OrchardPeerOwner::matches(orchard::wifi::PeerPortReport &r) {
    return valid() && port->published() && port->getProvider()==peer &&
        peer->inspect(station,r) && r.matches(initial) && r.station==assigned.station &&
        r.peer==assigned.peer && r.stationIndex==assigned.stationIndex &&
        r.peerIndex==assigned.peerIndex && r.unit==assigned.unit && valid();
}

// An unclaimed port still needs the same fresh renewal as CREATE. A
// claimed one uses the immutable pair until withdrawal, not its old time
// as evidence of a new 100 ms interval. Never wait on the MLAN thread.
unsigned OrchardPeerOwner::peerChannel(IO80211SkywalkInterface *sender) {
    Guard guard(busy);
    return guard ? checkedChannel(sender) : 0;
}

unsigned OrchardPeerOwner::checkedChannel(IO80211SkywalkInterface *sender) {
    if (!sender || sender!=station || stage!=Stage::checking || !network ||
        !callbacks.call || !callbacks.paired || !accepts || !valid()) return 0;
    const auto channel=initial.channel;
    orchard::wifi::PeerPortReport observed{};
    if (!callbacks.paired(host,initial) || !matches(observed)) return 0;
    if (!claimed) {
        orchard_peer_registration fresh{};
        if (!MarvellW8897MlanHost::readPeer(host,generation,true,fresh) ||
            !orchard_registration_renewed(&initial,&fresh,bound)) return 0;
    }
    return callbacks.paired(host,initial) && valid() && (claimed || creating(timeNS())) ? channel : 0;
}

bool OrchardPeerOwner::writable(const void *p,unsigned n) {
    return requested && valid() && accepts(card,p,n) && !stopping();
}

bool OrchardPeerOwner::snapshot(orchard_peer_registration &r) {
    return requested && valid() && MarvellW8897MlanHost::readPeer(host,generation,true,r) &&
        orchard_registration_renewed(&initial,&r,bound) && valid();
}

bool OrchardPeerOwner::acquire(const orchard_peer_registration &r,Hold &hold) {
    hold.valid=requested && valid() && orchard_registration_renewed(&initial,&r,bound);
    return hold.valid;
}

bool OrchardPeerOwner::inspect(Hold &hold,orchard::wifi::PeerPortReport &r) {
    return hold.valid && requested && matches(r);
}

bool OrchardPeerOwner::review(Hold &hold,const orchard_peer_registration &r) {
    orchard::wifi::PeerPortReport now{};
    orchard_peer_registration fresh{};
    return inspect(hold,now) && snapshot(fresh) && orchard_registration_same(&r,&fresh);
}

bool OrchardPeerOwner::commit(Hold &hold) {
    if (!hold.valid || !requested || claimed || stopping() || !creating(timeNS())) return false;
    hold.valid=false;
    claimed=true;
    return true;
}

IOReturn OrchardPeerOwner::create(IO80211SkywalkInterface *sender,apple80211_virt_if_create_data *data) {
    Guard guard(busy);
    if (!guard || claimed || stage!=Stage::checking || sender!=station || !valid()) return kIOReturnNotReady;
    requested=true;
    const auto result=orchard::wifi::createPeer(*this,data);
    requested=false;
    // A managed CREATE still has to return to the original caller, who
    // verifies the live pair and station's result before exposing output.
    if (result==kIOReturnSuccess && claimed && !stopping() && accepts!=ownsCreation)
        port->allowOutput();
    return result;
}

// The dispatcher must keep the original operation alive outside both
// queues and return its ticket to that same operation, never a retry.
bool OrchardPeerOwner::queueChange(orchard_sync_key key,const void *src,unsigned n,uint64_t &ticket) {
    Guard guard(busy);
    return guard && !pending && enqueueTiming(key,src,n,ticket);
}

bool OrchardPeerOwner::canDispatch() const {
    return claimed && stage==Stage::checking && queue && queue->inGate() && !stopping() &&
        peer && callbacks.call && callbacks.change && host;
}

bool OrchardPeerOwner::enqueueTiming(orchard_sync_key key,const void *src,unsigned n,uint64_t &ticket) {
    if (!canDispatch()) return false;
    peer->clearTemplates();
    orchard::wifi::PeerPortReport ports{};
    orchard_sync_request input{};
    OrchardPeerCall::Receipt call;
    uint64_t proof=0;
    if (!ticket && src && n && n==orchard_sync_size(key) && n<=sizeof(input.bytes) &&
        matches(ports) && callbacks.call &&
        callbacks.call->match(static_cast<IO80211Controller *>(card),initial,
                              OrchardPeerCall::Use::offer,key,src,n,call)) {
        input.key=key;
        input.count=n;
        __builtin_memcpy(input.bytes,src,orchard_sync_active(key));
        if (callbacks.change(host,initial,true,proof,&input) && proof && matches(ports) && call.consume()) {
            ticket=proof;
            return true;
        }
    }
    callbacks.change(host,initial,false,proof,nullptr);
    return false;
}

orchard_change_progress OrchardPeerOwner::progress(uint64_t ticket) {
    Guard guard(busy);
    return guard && !pending ? poll(ticket) : OrchardChangeInvalid;
}

orchard_change_progress OrchardPeerOwner::poll(uint64_t ticket) {
    orchard::wifi::PeerPortReport ports{};
    if (!ticket || !canDispatch() || !matches(ports))
        return OrchardChangeInvalid;
    auto result=MarvellW8897MlanHost::peerProgress(host,initial,ticket);
    return valid() ? result : OrchardChangeInvalid;
}

// The originator must already have normalized the OS request. Only the
// controller's own aligned record ever crosses the typed protocol call.
bool OrchardPeerOwner::read(orchard_sync_key key,orchard_sync_request &out) {
    Guard guard(busy);
    orchard::wifi::PeerPortReport ports{};
    const unsigned n=orchard_sync_size(key);
    if (!guard || pending || !n || n>sizeof(record.bytes) || !canDispatch() || !matches(ports))
        return false;
    record={};
    record.key=key;
    record.count=n;
    OrchardPeerCall::Scope span(*callbacks.call,static_cast<IO80211Controller *>(card),initial,
                                OrchardPeerCall::Use::reply,key,record.bytes,n);
    const bool ok=span && peer->invokeTiming(record,false)==kIOReturnSuccess &&
        span.consumed() && !stopping() && record.key==key && record.count==n;
    // The gate pins the controller, not the IFNETs. A callback can finish
    // against the old pair while a replacement is becoming observable.
    if (ok && !matches(ports)) {
        discardChange(true);
        return false;
    }
    if (ok) out=record;
    record={};
    return ok;
}

template<class Slot,class Submit>
bool OrchardPeerOwner::stageMessage(Slot &slot,typename Slot::Ticket &ticket,
                                    const typename Slot::Payload &input,Submit submit) {
    orchard::wifi::PeerPortReport ports{};
    if (!matches(ports)) {
        peer->clearTemplates();
        return false;
    }
    auto *data=slot.offer(ticket,input,assigned.station,assigned.peer,timeNS());
    if (!data) return false;
    if (submit(data)==kIOReturnSuccess && matches(ports) &&
        Slot::fresh(ticket,timeNS()) && slot.publish(input)) return true;
    peer->clearTemplates();
    return false;
}

template<class Slot,class Check>
bool OrchardPeerOwner::takeMessage(Slot &slot,const typename Slot::Ticket &ticket,
                                   typename Slot::Payload &out,Check check) {
    if (!slot.owns(ticket,assigned.station,assigned.peer)) return false;
    orchard::wifi::PeerPortReport ports{};
    if (!check() || !matches(ports) || !Slot::fresh(ticket,timeNS()) ||
        !slot.owns(ticket,assigned.station,assigned.peer) || !Slot::valid(slot.saved)) {
        peer->clearTemplates();
        return false;
    }
    out=slot.saved;
    slot.clear();
    return true;
}

bool OrchardPeerOwner::stageTemplate(OrchardPeerTemplate::Ticket &ticket,
                                     const OrchardPeerTemplate::Payload &input) {
    Guard guard(busy);
    if (!guard || pending || !canDispatch()) return false;
    return stageMessage(peer->syncTemplate,ticket,input,[this](auto *p) {
        return peer->setAWDL_SYNC_FRAME_TEMPLATE(p);
    });
}

bool OrchardPeerOwner::takeTemplate(const OrchardPeerTemplate::Ticket &ticket,
                                    OrchardPeerTemplate::Payload &out) {
    Guard guard(busy);
    if (!guard || pending || !canDispatch()) return false;
    return takeMessage(peer->syncTemplate,ticket,out,[this]{ return peer->templateAllowed(); });
}

bool OrchardPeerOwner::stageIndication(OrchardPeerIndication::Ticket &ticket,
                                       const OrchardPeerIndication::Payload &input) {
    Guard guard(busy);
    if (!guard || pending || !canDispatch()) return false;
    using MI=OrchardIndicationFormat;
    if (!MI::belongs(input,initial.local[1])) {
        peer->indication.clear();
        return false;
    }
    return stageMessage(peer->indication,ticket,input,[this](auto *p) {
        return peer->indication.saved.command==MI::immediate ?
            peer->setAWDL_OOB_REQUEST(p) : peer->setAWDL_OOB_AUTO_REQUEST(p);
    });
}

bool OrchardPeerOwner::takeIndication(const OrchardPeerIndication::Ticket &ticket,
                                      OrchardPeerIndication::Payload &out) {
    Guard guard(busy);
    if (!guard || pending || !canDispatch()) return false;
    return takeMessage(peer->indication,ticket,out,[this] {
        const auto &p=peer->indication.saved;
        return OrchardIndicationFormat::belongs(p,initial.local[1]) && peer->indicationAllowed(p.command);
    });
}

bool OrchardPeerOwner::submit(Update &op,const orchard_sync_request &input) {
    Guard guard(busy);
    if (!guard || op.owner || pending || serial==UINT64_MAX || !canDispatch()) return false;
    op.owner=this;
    op.serial=++serial;
    op.stationID=assigned.station;
    op.peerID=assigned.peer;
    const auto n=orchard_sync_size(input.key);
    if (!n || n>sizeof(record.bytes) || n!=input.count) {
        discardChange(true);
        return false;
    }
    record={};
    record.key=input.key;
    record.count=n;
    __builtin_memcpy(record.bytes,input.bytes,orchard_sync_active(input.key));
    OrchardPeerCall::Scope span(*callbacks.call,static_cast<IO80211Controller *>(card),initial,
                                OrchardPeerCall::Use::offer,record.key,record.bytes,n);
    if (!span || !enqueueTiming(record.key,record.bytes,n,pending)) {
        record={};
        return false;
    }
    if (span.consumed() && !stopping()) return true;
    discardChange(true);
    return false;
}

bool OrchardPeerOwner::owns(const Update &op) const {
    return op.owner==this && op.serial==serial && pending && op.stationID==assigned.station &&
        op.peerID==assigned.peer && canDispatch();
}

void OrchardPeerOwner::discardChange(bool cancel) {
    peer->clearTemplates();
    uint64_t ticket=pending;
    pending=0;
    record={};
    if (cancel) callbacks.change(host,initial,false,ticket,nullptr);
}

bool OrchardPeerOwner::abandon(const Update &op) {
    Guard guard(busy);
    if (!guard || !owns(op)) return false;
    discardChange(true);
    return true;
}

OrchardPeerOwner::Result OrchardPeerOwner::complete(const Update &op) {
    Guard guard(busy);
    if (!guard || !owns(op)) return Result::invalid;
    const auto state=poll(pending);
    if (state==OrchardChangePending) return Result::waiting;
    bool ok=false;
    if (state==OrchardChangeCanConfirm && !stopping()) {
        OrchardPeerCall::Scope span(*callbacks.call,static_cast<IO80211Controller *>(card),initial,
                                    OrchardPeerCall::Use::confirm,record.key,record.bytes,record.count,pending);
        orchard::wifi::PeerPortReport ports{};
        ok=span && peer->invokeTiming(record,true)==kIOReturnSuccess && span.consumed() && matches(ports);
    }
    discardChange(!ok);
    return ok ? Result::applied : Result::invalid;
}

bool OrchardPeerInterface::withdraw() {
    if (!queue || !queue->inGate()) return false;
    if (closed) return true;
    closed=true;
    clearTemplates();
    if (ops.call) ops.call->cancel();
    if (ops.change && ops.host
#ifdef ORCHARD_PEER_STANDBY
        && binding.adapter
#endif
    ) {
        uint64_t none=0;
        ops.change(ops.host,binding,false,none,nullptr);
    }
    return true;
}

bool OrchardPeerOwner::stop() {
    __atomic_store_n(&closing,true,__ATOMIC_RELEASE);
    Guard guard(busy);
    if (!guard) return false;
    if (stage==Stage::idle || stage==Stage::retired) return true;
    if (stage==Stage::stopped || stage==Stage::detached || !queue->inGate()) return false;
#ifdef ORCHARD_CONTROLLER_PEER
    if (!unpublishController()) return false;
#endif
    if (!withdrawCapabilities()) return false;
    // Withdraw the protocol once, even if BSD finalization must retry.
    // The interface cancels the worker; the owner only retires its record.
    if (!peer->withdraw()) return false;
    discardChange(false);
    claimed=false;
    if ((port && !port->quiesce()) || peer->getBSDInterface()) return false;
    stage=Stage::stopped;
    return true;
}

bool OrchardPeerOwner::disconnect() {
    Guard guard(busy);
    if (!guard || stage!=Stage::stopped || queue->inGate() || queue->onThread()) return false;
    if (network && !port->isInactive()) card->IONetworkController::detachInterface(port,false);
    if (!peer->isInactive()) peer->terminate(0);
    stage=Stage::detached;
    return true;
}

bool OrchardPeerOwner::retire() {
    Guard guard(busy);
    if (!guard || stage!=Stage::detached || !queue->inGate() ||
#ifdef ORCHARD_CONTROLLER_PEER
        // The family may have recorded the port even without a typed CREATE.
        !card || card->getWorkQueue()!=queue || orchardGetAwdl(card)==peer ||
#endif
        !peer->isInactive() || peer->getParentEntry(gIOServicePlane) || peer->isOpen() ||
        (port && !port->drained()) ||
        (network && (!port->isInactive() || port->isOpen() || port->getParentEntry(gIOServicePlane))))
        return false;
    releaseSkywalk();
    return true;
}

#include "PeerCache.inc"
#include "PeerLifecycle.inc"
#include "PeerService.inc"
