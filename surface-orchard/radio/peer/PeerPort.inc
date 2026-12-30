// SPDX-License-Identifier: GPL-2.0-only
#ifdef ORCHARD_PEER_REPLY
OrchardPeerPort::Delivery::Delivery(OrchardPeerPort &p,bool wait) {
    if (!p.deliveryLock) return;
    if (wait) IORecursiveLockLock(p.deliveryLock);
    else if (!IORecursiveLockTryLock(p.deliveryLock)) return;
    if (__atomic_exchange_n(&p.delivering,true,__ATOMIC_ACQ_REL)) IORecursiveLockUnlock(p.deliveryLock);
    else held=&p;
}

OrchardPeerPort::Delivery::~Delivery() {
    if (!held) return;
    __atomic_store_n(&held->delivering,false,__ATOMIC_RELEASE);
    IORecursiveLockUnlock(held->deliveryLock);
}
#endif

OrchardPeerPort::Turn::Turn(OrchardPeerPort &p,bool wait) {
    if (!p.turnLock) return;
    if (wait) IORecursiveLockLock(p.turnLock);
    else if (!IORecursiveLockTryLock(p.turnLock)) return;
    if (__atomic_exchange_n(&p.busy,true,__ATOMIC_ACQ_REL)) IORecursiveLockUnlock(p.turnLock);
    else held=&p;
}

#ifdef ORCHARD_PEER_BIND_GUARD
OrchardPeerPort::Turn::~Turn() { release(); }
void OrchardPeerPort::Turn::release() {
#else
OrchardPeerPort::Turn::~Turn() {
#endif
    if (!held) return;
    __atomic_store_n(&held->busy,false,__ATOMIC_RELEASE);
    IORecursiveLockUnlock(held->turnLock);
#ifdef ORCHARD_PEER_BIND_GUARD
    held=nullptr;
#endif
}

#ifdef ORCHARD_PEER_EARLY_MAC
bool OrchardPeerPort::configure(OrchardPeerInterface *p,IO80211SkywalkInterface *sta,uint64_t start) {
    if (!start || addressStart) return false;
    addressStart=start;
#else
bool OrchardPeerPort::configure(OrchardPeerInterface *p,IO80211SkywalkInterface *sta) {
#endif
    if (peer || !p || !sta || sta==p || !p->attachmentCurrent() || sta->isInactive() ||
        sta->getController()!=p->card || sta->getInterfaceRole()!=1 || !sta->getBSDInterface() ||
        !IOEthernetInterface::init(p->card)) return false;
    turnLock=IORecursiveLockAlloc();
    if (!turnLock) return false;
#ifdef ORCHARD_PEER_REPLY
    deliveryLock=IORecursiveLockAlloc();
    if (!deliveryLock) return false;
#endif
    p->retain();
    sta->retain();
    peer=p;
    station=sta;
    memcpy(address,p->portAddress(1),sizeof(address));
#ifdef ORCHARD_PEER_EARLY_MAC
    originalMain=station->getBSDInterface();
    uint8_t hardware[6]{};
    if (!originalMain || !(mainIndex=ifnet_index(originalMain)) || ifnet_addrlen(originalMain)!=6 ||
        !p->stationAddress(checkedStation) || ifnet_lladdr_copy_bytes(originalMain,hardware,6) ||
        memcmp(hardware,checkedStation,6) || !memcmp(hardware,address,6) ||
        originalMain!=station->getBSDInterface()) return false;
#endif
    // 1498 bytes including the Ethernet header; the peer SNAP adds 16.
    return setMaxTransferUnit(1484) && getMaxTransferUnit()==1484 &&
           setProperty("HiddenInterface",kOSBooleanTrue) &&
           setProperty(kIOMACAddress,address,sizeof(address)) && p->attachmentCurrent();
}

// IOEthernetInterface::init AND configureInterface can both install the
// station's default output action. Neither may send on this port.
bool OrchardPeerPort::registerOutputHandler(OSObject *target,IOOutputAction action) {
    return target && action && IOEthernetInterface::registerOutputHandler(
        this,static_cast<IOOutputAction>(&OrchardPeerPort::enqueue));
}

UInt32 OrchardPeerPort::enqueue(mbuf_t packet,void *) {
    bool queued=false;
    if (packet && __atomic_load_n(&accepted,__ATOMIC_ACQUIRE)) {
        Turn turn(*this);
        // quiesce() cannot drain the port until this borrow ends. Never
        // wait on a controller gate from an ifnet output callback.
        if (turn && published() && !isInactive() && peer && !peer->isInactive()) {
            auto fn=getIfnet();
            const auto &ops=peer->ops;
            if (ops.output && online(fn))
                queued=ops.output(ops.host,peer->binding,packet);
        }
    }
    if (packet) mbuf_freem(packet);
    return queued ? kIOReturnOutputSuccess : kIOReturnOutputDropped;
}

#ifdef ORCHARD_PEER_SUBTYPE
// XNU 24.6: IFEF_AWDL_MASK includes local-private, alternative ND6
// and restricted receive. Only observe the system's settings.
static bool orchardPeerRole(const OrchardPeerPort &port) {
    constexpr UInt32 mask=0x001e0000;
    const auto flags=port.getExtraFlags();
    return flags!=~UInt32(0) && (flags&mask)==mask;
}
#endif

bool OrchardPeerPort::paired(ifnet_t fn) const {
    if (!fn || fn!=assigned || !peer || !station || !published() ||
        !__atomic_load_n(&accepted,__ATOMIC_ACQUIRE) || isInactive() || peer->isInactive() ||
        station->isInactive() || getIfnet()!=fn || getController()!=peer->card ||
#ifdef ORCHARD_PEER_SUBTYPE
        !orchardPeerRole(*this) ||
#endif
        ifnet_index(fn)!=index || ifnet_unit(fn)!=unit || ifnet_addrlen(fn)!=6) return false;
    const auto &ops=peer->ops;
    uint8_t mac[6]{};
    return !ifnet_lladdr_copy_bytes(fn,mac,6) && !memcmp(mac,address,6) &&
        ops.host && ops.paired && ops.paired(ops.host,peer->binding) && published();
}

// Called only by the thread holding busy. An overlapping flag change
// invalidates the previous admission even when the new call cannot wait.
bool OrchardPeerPort::online(ifnet_t fn) const {
    const unsigned mask=IFF_UP|IFF_RUNNING|IFF_MULTICAST;
    return running && paired(fn) && (ifnet_flags(fn)&(mask|IFF_PROMISC|IFF_ALLMULTI))==mask &&
        __atomic_load_n(&flagSerial,__ATOMIC_ACQUIRE)==running;
}

#ifdef ORCHARD_PEER_INTENT
// BSD may already have set IFF_UP by the time the address readbacks
// authorize this port. Remember only a serial, never an extra ifnet.
bool OrchardPeerPort::requestedUp(ifnet_t fn,uint64_t serial) const {
    constexpr unsigned mask=IFF_UP|IFF_RUNNING|IFF_MULTICAST|IFF_PROMISC|IFF_ALLMULTI;
    uint8_t mac[6]{};
    return serial && fn && fn==assigned && fn==getIfnet() && published() && registered() &&
        peer && station && !isInactive() && !peer->isInactive() && !station->isInactive() &&
        getController()==peer->card && orchardPeerRole(*this) &&
        ifnet_index(fn)==index && ifnet_unit(fn)==unit && ifnet_addrlen(fn)==6 &&
        !ifnet_lladdr_copy_bytes(fn,mac,6) && !memcmp(mac,address,6) &&
        (ifnet_flags(fn)&mask)==(IFF_UP|IFF_MULTICAST) && fn==getIfnet() && published() &&
        serial==__atomic_load_n(&flagSerial,__ATOMIC_ACQUIRE);
}

// The retained network worker, never the Wi-Fi gate, completes an
// outstanding UP after the pair is admitted. No polling or new demand.
void OrchardPeerPort::resumeRequested() {
    Turn turn(*this);
    if (!turn || !pendingUp || !__atomic_load_n(&accepted,__ATOMIC_ACQUIRE) ||
        !peer || !peer->queue || peer->queue->inGate() || peer->queue->onThread()) return;
    const auto serial=pendingUp;
    pendingUp=0;
    auto fn=getIfnet();
    if (running || !requestedUp(fn,serial) || !paired(fn) || !requestedUp(fn,serial)) return;
    const auto membership=orchard_group_next(&groupSerial);
    if (!membership || !setFlags(IFF_RUNNING)) return;
    running=serial;
    if (online(fn)) {
        (void)syncGroups(fn,membership,true);
    } else {
        running=0;
        if (fn==getIfnet() && fn==assigned && ifnet_index(fn)==index && ifnet_unit(fn)==unit)
            (void)setFlags(0,IFF_RUNNING);
    }
}
#endif

SInt32 OrchardPeerPort::performCommand(IONetworkController *controller,unsigned long command,
                                      void *arg,void *) {
    if (command!=SIOCSIFFLAGS && command!=SIOCADDMULTI && command!=SIOCDELMULTI) return EOPNOTSUPP;
    if (!arg || !controller || controller!=getController()) return EINVAL;
    if (command!=SIOCSIFFLAGS) return groupCommand(controller,arg);
    const auto serial=orchard_group_next(&flagSerial);
    const auto membership=orchard_group_next(&groupSerial);
    Turn turn(*this);
    if (!turn) return EBUSY;
    if (!published()) return ENXIO;
#ifdef ORCHARD_PEER_INTENT
    pendingUp=0;
#endif
    running=0;
    groupsQueued=0;
    auto fn=getIfnet();
    int result=ENXIO;
    if (fn && fn==arg && fn==assigned && published() && peer && controller==peer->card) {
        // XNU has already set IFF_UP. Never call the Ethernet superclass:
        // its normal transition can enable/disable the shared station.
        const bool up=ifnet_flags(fn)&IFF_UP;
#ifdef ORCHARD_PEER_INTENT
        if (up && !__atomic_load_n(&accepted,__ATOMIC_ACQUIRE) && requestedUp(fn,serial)) {
            pendingUp=serial;
            return ENXIO; // not running yet; retain the existing BSD result
        }
#endif
        if (up && serial && paired(fn) &&
            (ifnet_flags(fn)&(IFF_MULTICAST|IFF_PROMISC|IFF_ALLMULTI))==IFF_MULTICAST &&
            setFlags(IFF_RUNNING)) {
            running=serial;
            if (online(fn)) result=0;
            else running=0;
        }
        if (!running && setFlags(0,IFF_RUNNING) && !up &&
            !(ifnet_flags(fn)&(IFF_UP|IFF_RUNNING))) result=0;
        if (!result) (void)syncGroups(fn,membership,up);
    }
    return result;
}

bool OrchardPeerPort::initIfnetParams(struct ifnet_init_params *params) {
    if (!params || !peer || !station || __atomic_load_n(&closed,__ATOMIC_ACQUIRE) ||
        !IOEthernetInterface::initIfnetParams(params)) return false;
    params->uniqueid=address;
    params->uniqueid_len=sizeof(address);
    return true;
}

IOService *OrchardPeerPort::getProvider() const {
    if (__atomic_load_n(&attached,__ATOMIC_ACQUIRE)) return peer;
    return IOEthernetInterface::getProvider();
}

// XNU skips IPv6 attachment without multicast. The parent must have
// advertised it before attach; we never add this flag or change STA filters.
static bool orchardPeerDown(ifnet_t fn) {
    const unsigned mask=IFF_UP|IFF_RUNNING|IFF_MULTICAST|IFF_PROMISC|IFF_ALLMULTI;
    return fn && (ifnet_flags(fn)&mask)==IFF_MULTICAST;
}

#include "PeerGroupPort.inc"

bool OrchardPeerPort::eligible(ifnet_t fn,Step step) {
    if (!fn || !peer || !station || !peer->attachmentCurrent() || !peer->queue->inGate() ||
        isInactive() || station->isInactive() || peer->getBSDInterface() || published() ||
        __atomic_load_n(&closed,__ATOMIC_ACQUIRE) ||
        getController()!=peer->card || station->getController()!=peer->card ||
        station->getInterfaceRole()!=1 || peer->getInterfaceRole()!=APPLE80211_VIF_AWDL) return false;
    auto main=station->getBSDInterface();
    auto name=ifnet_name(fn);
    uint8_t hardware[6]{};
    if (!(main && main!=fn && name && !strcmp(name,"awdl") && ifnet_addrlen(fn)==6 &&
        orchardPeerDown(fn) && ifnet_index(fn) && ifnet_index(main) &&
        ifnet_index(fn)!=ifnet_index(main) && ifnet_addrlen(main)==6 &&
        !ifnet_lladdr_copy_bytes(main,hardware,6))) return false;
#ifdef ORCHARD_PEER_RELAY
    uint8_t live[6]{};
#ifdef ORCHARD_PEER_BIND_GUARD
    if (!sameChild(fn)) return false;
#endif
    if (getIfnet()!=fn || ifnet_index(fn)!=index || ifnet_unit(fn)!=unit ||
        !peer->stationAddress(live) || memcmp(hardware,live,6) || !memcmp(hardware,address,6))
        return false;
#ifdef ORCHARD_PEER_EARLY_MAC
    (void)step;
    if (main!=originalMain || mainIndex!=ifnet_index(main) || memcmp(checkedStation,live,6)) return false;
#else
    if (step==Step::inspect) {
        mainIndex=ifnet_index(main);
        memcpy(checkedStation,live,6);
    } else if (mainIndex!=ifnet_index(main) || memcmp(checkedStation,live,6)) return false;
#endif
#else
    (void)step;
    if (memcmp(hardware,peer->portAddress(0),6)) return false;
#endif
    return peer->attachmentCurrent() && station->getBSDInterface()==main;
}

#ifdef ORCHARD_PEER_BIND_GUARD
IOReturn OrchardPeerPort::gated(Step step,const OrchardPeerBindCheck *check) {
    struct Request { Step step; const OrchardPeerBindCheck *check; } request{step,check};
#else
IOReturn OrchardPeerPort::gated(Step step) {
#endif
    if (!peer || !peer->queue) return kIOReturnNotReady;
    auto operation=[](OSObject *obj,void *context,void *,void *,void *) -> IOReturn {
        auto self=static_cast<OrchardPeerPort *>(obj);
        auto p=self->peer;
#ifndef ORCHARD_PEER_BIND_GUARD
        auto fn=self->getIfnet();
#endif
        if (!p || !p->queue || !p->queue->inGate()) return kIOReturnNotReady;
#ifdef ORCHARD_PEER_BIND_GUARD
        const auto &request=*static_cast<const Request *>(context);
        const auto requested=request.step;
        // Cleanup must remain possible after expiry or shutdown.
        if (requested!=Step::withdraw && (!request.check || !request.check->current())) return kIOReturnNotReady;
#else
        const auto requested=*static_cast<Step *>(context);
#endif
        if (requested==Step::withdraw) {
            if (!self->prepared) return kIOReturnNotReady;
#ifdef ORCHARD_PEER_BIND_GUARD
            // Both providers can now point at a replacement. Only the
            // exact handle prepared by this port can be finalized here.
            auto fn=self->getIfnet();
            if (!fn || self->assigned!=fn) return kIOReturnNotReady;
#endif
            if (p->getBSDInterface()) {
                if (!fn || p->getBSDInterface()!=fn) return kIOReturnNotReady;
                p->finalizeBSDInterface(fn,0);
                if (p->getBSDInterface()) return kIOReturnNotReady;
            }
#ifdef ORCHARD_PEER_BIND_GUARD
            if (self->getIfnet()!=fn) return kIOReturnNotReady;
#endif
            self->prepared=false;
            self->assigned=nullptr;
            self->running=0;
            __atomic_store_n(&self->attached,false,__ATOMIC_RELEASE);
            return kIOReturnSuccess;
        }
#ifdef ORCHARD_PEER_BIND_GUARD
        // The worker released the port before entering runAction. A detach
        // takes precedence; never wait for it while holding the Wi-Fi gate.
        Turn inner(*self);
        if (!inner || !request.check->current() ||
            __atomic_load_n(&self->closed,__ATOMIC_ACQUIRE)) return kIOReturnNotReady;
        auto fn=self->getIfnet();
#endif
        if (!self->eligible(fn,requested)) return kIOReturnNotReady;
        if (requested==Step::inspect) return kIOReturnSuccess;
        char name[IFNAMSIZ]{};
        int n=snprintf(name,sizeof(name),"awdl%u",unsigned(ifnet_unit(fn)));
        uint8_t live[6]{};
        if (n<1 || size_t(n)>=sizeof(name) || ifnet_lladdr_copy_bytes(fn,live,6) ||
            memcmp(live,self->address,6) || !p->setProperty("IOInterfaceName",name) ||
            !p->setProperty(kIOInterfaceNamePrefix,"awdl") ||
            !p->setProperty(kIOInterfaceUnit,ifnet_unit(fn),32) || !self->eligible(fn,requested))
            return kIOReturnNotReady;
#ifdef ORCHARD_PEER_BIND_GUARD
        if (!request.check->current() || !self->sameChild(fn)) return kIOReturnNotReady;
#endif
        const auto result=p->prepareBSDInterface(fn,0);
        self->prepared=p->getBSDInterface()==fn;
#ifdef ORCHARD_PEER_BIND_GUARD
        // A partially successful or cancelled preparation also owns its
        // withdrawal. Recording the handle does not publish the interface.
        if (self->prepared) self->assigned=fn;
        if (!request.check->current() || !self->sameChild(fn)) return kIOReturnNotReady;
#endif
        orchard::wifi::PeerPortReport report{};
        if (result || !self->prepared || !p->inspect(self->station,report) ||
#ifdef ORCHARD_PEER_BIND_GUARD
            !self->sameChild(fn) || report.stationIndex!=self->mainIndex ||
            memcmp(report.stationMac,self->checkedStation,6) ||
#endif
#ifdef ORCHARD_PEER_SUBTYPE
            self->getIfnet()!=fn || !orchardPeerRole(*self) ||
#endif
            !orchardPeerDown(fn) || __atomic_load_n(&self->closed,__ATOMIC_ACQUIRE))
            return kIOReturnNotReady;
#ifndef ORCHARD_PEER_BIND_GUARD
        self->assigned=fn;
        self->index=ifnet_index(fn);
        self->unit=ifnet_unit(fn);
        __atomic_store_n(&self->attached,true,__ATOMIC_RELEASE);
#endif
        return kIOReturnSuccess;
    };
    auto q=peer->queue;
#ifdef ORCHARD_PEER_BIND_GUARD
#ifdef ORCHARD_PEER_TRY_PUBLISH
    if (step!=Step::withdraw) {
        if (!check || !check->enter || !check->turn || !check->current() || q->inGate() || q->onThread())
            return kIOReturnNotReady;
        struct Call { OrchardPeerPort *port; Request *request; decltype(+operation) action; };
        Call call{this,&request,+operation};
        auto run=[](void *ctx) {
            auto &v=*static_cast<Call *>(ctx);
            return v.action(v.port,v.request,nullptr,nullptr,nullptr)==kIOReturnSuccess;
        };
        return check->enter(check->turn,q,run,&call) ? kIOReturnSuccess : kIOReturnNotReady;
    }
#endif
    if (q->inGate()) return operation(this,&request,nullptr,nullptr,nullptr);
    return q->runAction(operation,this,&request,nullptr,nullptr,nullptr);
#else
    if (q->inGate()) return operation(this,&step,nullptr,nullptr,nullptr);
    return q->runAction(operation,this,&step,nullptr,nullptr,nullptr);
#endif
}

#ifdef ORCHARD_PEER_EARLY_MAC
bool OrchardPeerPort::attachingChild(ifnet_t fn) const {
    uint64_t now=0;
    absolutetime_to_nanoseconds(mach_continuous_time(),&now);
    if (!addressStart || now<addressStart || now-addressStart>=5000000000ULL ||
        __atomic_load_n(&closed,__ATOMIC_ACQUIRE) || !fn || fn==originalMain || fn!=getIfnet() ||
        !index || index==mainIndex || isInactive() || station->isInactive() ||
        peer->isInactive() || peer->queue->inGate() || peer->queue->onThread() ||
        (getInterfaceState()&(kIONetworkInterfaceRegisteredState|kIONetworkInterfaceDisabledState))) return false;
    const char *name=ifnet_name(fn);
    return name && !strcmp(name,"awdl") && orchardPeerDown(fn) && ifnet_addrlen(fn)==6 &&
           ifnet_index(fn)==index && ifnet_unit(fn)==unit;
}

// IONetworkStack still owns this attach callback. It has not published
// Registered or dispatched a final detach. A link-address change can
// notify BSD synchronously: hold neither the port mutex nor the Wi-Fi
// gate. Returning from this callback never grants access to the data path.
void OrchardPeerPort::Turn::addressChild() {
    auto *p=held;
    auto fn=p->getIfnet();
    if (!fn || fn==p->originalMain || p->assigned) return;
    p->index=ifnet_index(fn);
    p->unit=ifnet_unit(fn);
    uint8_t before[6]{};
    if (!p->attachingChild(fn) || ifnet_lladdr_copy_bytes(fn,before,6)) return;
    const bool change=memcmp(before,p->address,6)!=0;
    if (change && memcmp(before,p->peer->portAddress(0),6) && memcmp(before,p->checkedStation,6)) return;
    __atomic_store_n(&p->addressing,true,__ATOMIC_RELEASE);
    release();
    if (p->attachingChild(fn) && (!change || !ifnet_set_lladdr(fn,p->address,6))) {
        Turn again(*p);
        uint8_t after[6]{};
        if (again && p->attachingChild(fn) && !ifnet_lladdr_copy_bytes(fn,after,6) &&
            !memcmp(after,p->address,6) && p->attachingChild(fn)) p->assigned=fn;
    }
    __atomic_store_n(&p->addressing,false,__ATOMIC_RELEASE);
}
#endif

IOReturn OrchardPeerPort::attachToDataLinkLayer(IOOptionBits opts,void *arg) {
    Turn turn(*this);
    if (!turn || !peer || !peer->queue || peer->queue->onThread() || peer->queue->inGate() ||
        claimed || __atomic_load_n(&closed,__ATOMIC_ACQUIRE))
        return kIOReturnNotReady;
    claimed=true;
#ifdef ORCHARD_PEER_SUBTYPE
    // Match the station's Wi-Fi subfamily before IONetworkInterface
    // allocates its ifnet. The AWDL role is a separate observation.
    if (!setInterfaceSubType(3) || __atomic_load_n(&closed,__ATOMIC_ACQUIRE))
        return kIOReturnNotReady;
#endif
    auto status=IOEthernetInterface::attachToDataLinkLayer(opts,arg);
    if (status) return status;
    __atomic_store_n(&baseAttached,true,__ATOMIC_RELEASE);
#ifdef ORCHARD_PEER_RELAY
#ifdef ORCHARD_PEER_EARLY_MAC
    turn.addressChild();
#endif
    // IONetworkStack still has work to do after this callback. Do not
    // wait for the Wi-Fi gate or synchronously detach inside registration.
    return kIOReturnSuccess;
#else
    // The base attachment uses the controller MAC. Only replace it on
    // this new, down, private ifnet, with the verified firmware address.
    // The networking call must not hold the Wi-Fi gate.
    auto fn=getIfnet();
    uint8_t original[6]{};
    if (fn && !gated(Step::inspect) && fn==getIfnet() && !ifnet_lladdr_copy_bytes(fn,original,6) &&
        !__atomic_load_n(&closed,__ATOMIC_ACQUIRE) && orchardPeerDown(fn) &&
        (!memcmp(original,address,6) ||
         (!memcmp(original,peer->portAddress(0),6) && !ifnet_set_lladdr(fn,address,6))) &&
        !gated(Step::publish) && published()) return kIOReturnSuccess;
    __atomic_store_n(&closed,true,__ATOMIC_RELEASE);
    if (!prepared || !gated(Step::withdraw)) {
        IOEthernetInterface::detachFromDataLinkLayer(opts,arg);
        __atomic_store_n(&baseAttached,false,__ATOMIC_RELEASE);
    }
    return kIOReturnNotReady;
#endif
}

#ifdef ORCHARD_PEER_RELAY
bool OrchardPeerPort::registered() const {
    const auto state=getInterfaceState();
    return (state&(kIONetworkInterfaceRegisteredState|kIONetworkInterfaceDisabledState))==
        kIONetworkInterfaceRegisteredState;
}

#ifdef ORCHARD_PEER_BIND_GUARD
#ifdef ORCHARD_PEER_CHILD_ID
bool OrchardPeerPort::originalChild(ifnet_t fn) const {
    return fn && assigned==fn && getIfnet()==fn;
}
#endif
// The port turn pins lifetime, not registration or the BSD identity.
// Check the original index and unit after each external callback.
bool OrchardPeerPort::sameChild(ifnet_t fn) const {
#ifdef ORCHARD_PEER_CHILD_ID
    if (!originalChild(fn)) return false;
#endif
    if (!fn || !index || getIfnet()!=fn || isInactive() || !registered() ||
        !__atomic_load_n(&baseAttached,__ATOMIC_ACQUIRE) ||
        __atomic_load_n(&closed,__ATOMIC_ACQUIRE)) return false;
    const char *name=ifnet_name(fn);
    return name && !strcmp(name,"awdl") && ifnet_index(fn)==index && ifnet_unit(fn)==unit &&
           ifnet_addrlen(fn)==6 && orchardPeerDown(fn);
}

// The owner pins the port, not a borrowed ifnet. No port lock or BSD
// pointer crosses the Wi-Fi gate handoff in a bind turn.
bool OrchardPeerPort::Turn::handoff(Step step,OrchardPeerBindCheck check,ifnet_t &fn) {
    auto *port=held;
    if (!port || !check.current() || !port->sameChild(fn)) return false;
    const auto before=port->bindingStep;
    fn=nullptr;
    release();
    if (port->gated(step,&check)) return false;
    Turn next(*port);
    if (!next || !check.current() || port->bindingStep!=before ||
        __atomic_load_n(&port->closed,__ATOMIC_ACQUIRE)) return false;
    auto current=port->getIfnet();
    if (!port->sameChild(current) || port->peer->isInactive() || port->station->isInactive())
        return false;
#ifdef ORCHARD_PEER_SUBTYPE
    if (step==Step::publish && !orchardPeerRole(*port)) return false;
#endif
    held=next.held;
    next.held=nullptr;
    fn=current;
    return true;
}
#endif

#ifdef ORCHARD_PEER_BIND_GUARD
bool OrchardPeerPort::bindRegistered(UInt32 &progress,OrchardPeerBindCheck check) {
    if (!check.current()) return false;
#else
bool OrchardPeerPort::bindRegistered(UInt32 &progress) {
#endif
    Turn turn(*this);
    if (__atomic_load_n(&closed,__ATOMIC_ACQUIRE)) return false;
    // Attachment can still own the turn. The owner's original publication
    // deadline covers this wait; absence of registration never grants a bind.
    if (!turn || !__atomic_load_n(&baseAttached,__ATOMIC_ACQUIRE)) return true;
#ifdef ORCHARD_PEER_EARLY_MAC
    if (__atomic_load_n(&addressing,__ATOMIC_ACQUIRE)) return true;
#endif
    if (!peer || !peer->queue || peer->queue->inGate() || peer->queue->onThread() ||
        !claimed || isInactive() || peer->isInactive() || published() ||
        progress!=UInt32(bindingStep)) return false;
#ifdef ORCHARD_PEER_BIND_GUARD
    if (!registered()) return bindingStep==Bind::pending &&
        !(getInterfaceState()&kIONetworkInterfaceDisabledState);
#else
    if (!registered()) return bindingStep==Bind::pending;
#endif
    auto fn=getIfnet();
    if (!fn || !orchardPeerDown(fn)) return false;
    if (bindingStep==Bind::pending) {
#ifdef ORCHARD_PEER_EARLY_MAC
        if (!sameChild(fn)) return false;
#else
        index=ifnet_index(fn);
        unit=ifnet_unit(fn);
        if (!index) return false;
#ifdef ORCHARD_PEER_CHILD_ID
        // An index and unit can be reused while the worker waits for the
        // gate. Preserve the original identity before any address change.
        if (assigned || getIfnet()!=fn) return false;
        assigned=fn;
#endif
#endif
        bindingStep=Bind::registered;
    } else if (index!=ifnet_index(fn) || unit!=ifnet_unit(fn)) {
        return false;
    } else if (bindingStep==Bind::registered) {
        uint8_t original[6]{};
#ifdef ORCHARD_PEER_BIND_GUARD
        if (!turn.handoff(Step::inspect,check,fn) ||
            ifnet_lladdr_copy_bytes(fn,original,6) || !sameChild(fn) || !check.current()) return false;
#else
        if (gated(Step::inspect) || fn!=getIfnet() || !registered() ||
            ifnet_lladdr_copy_bytes(fn,original,6) || !orchardPeerDown(fn) ||
            __atomic_load_n(&closed,__ATOMIC_ACQUIRE)) return false;
#endif
#ifdef ORCHARD_PEER_EARLY_MAC
        // Never change a registered child, even if it inherited a known address.
        if (memcmp(original,address,6)) return false;
#else
        // Only a fresh DOWN child may inherit the controller address. The
        // station is never written, including when a private address is active.
        if (memcmp(original,address,6) &&
            ((memcmp(original,peer->portAddress(0),6) && memcmp(original,checkedStation,6)) ||
             ifnet_set_lladdr(fn,address,6))) return false;
#endif
        if (fn!=getIfnet() || !registered() || !orchardPeerDown(fn) ||
            ifnet_lladdr_copy_bytes(fn,original,6) || memcmp(original,address,6)) return false;
#ifdef ORCHARD_PEER_BIND_GUARD
        if (!sameChild(fn) || !check.current()) return false;
#endif
        bindingStep=Bind::addressed;
    } else if (bindingStep==Bind::addressed) {
#ifdef ORCHARD_PEER_BIND_GUARD
        // Preparation may succeed while this interface is disabled, or
        // registration may be lost while returning from the Wi-Fi gate.
        // Leave prepared set for withdrawal, but never publish that port.
        uint8_t current[6]{};
        if (!turn.handoff(Step::publish,check,fn) || !prepared || assigned!=fn ||
            !sameChild(fn) || ifnet_lladdr_copy_bytes(fn,current,6) || memcmp(current,address,6) ||
            !sameChild(fn) || peer->isInactive() || station->isInactive() || !check.current()) return false;
        __atomic_store_n(&attached,true,__ATOMIC_RELEASE);
#else
        if (gated(Step::publish) || !published() || !registered()) return false;
#endif
        bindingStep=Bind::prepared;
    } else return false;
    if (__atomic_load_n(&closed,__ATOMIC_ACQUIRE)) return false;
    progress=UInt32(bindingStep);
    return true;
}
#endif

bool OrchardPeerPort::quiesce() {
    __atomic_store_n(&closed,true,__ATOMIC_RELEASE);
    // Do not wait for an asynchronous attach while holding the work
    // queue. The owner must retain the port on any inconclusive drain.
#ifdef ORCHARD_PEER_REPLY
    Delivery drain(*this);
    if (deliveryLock && !drain) return false;
#endif
    Turn turn(*this);
#ifdef ORCHARD_PEER_EARLY_MAC
    if (__atomic_load_n(&addressing,__ATOMIC_ACQUIRE)) return false;
#endif
    return turn && (!prepared || !gated(Step::withdraw));
}

void OrchardPeerPort::detachFromDataLinkLayer(IOOptionBits opts,void *arg) {
    // IONetworkStack releases the unit as soon as this call returns.
    // Keep the last turn through the synchronous superclass detach.
    __atomic_store_n(&closed,true,__ATOMIC_RELEASE);
    if (!peer || !peer->queue || peer->queue->onThread() || peer->queue->inGate()) return;
#ifdef ORCHARD_PEER_REPLY
    Delivery drain(*this,true);
    if (!drain) return;
#endif
    Turn turn(*this,true);
    if (turn && (!prepared || !gated(Step::withdraw)) &&
        __atomic_load_n(&baseAttached,__ATOMIC_ACQUIRE)) {
        IOEthernetInterface::detachFromDataLinkLayer(opts,arg);
        __atomic_store_n(&baseAttached,false,__ATOMIC_RELEASE);
    }
}

void OrchardPeerPort::free() {
#ifdef ORCHARD_PEER_REPLY
    if (deliveryLock) {
        IORecursiveLockFree(deliveryLock);
        deliveryLock=nullptr;
    }
#endif
    if (turnLock) {
        IORecursiveLockFree(turnLock);
        turnLock=nullptr;
    }
    OSSafeReleaseNULL(station);
    OSSafeReleaseNULL(peer);
    IOEthernetInterface::free();
}
