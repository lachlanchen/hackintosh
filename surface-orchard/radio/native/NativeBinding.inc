// SPDX-License-Identifier: GPL-2.0-only
// Controller, Skywalk station and BSD port registration. Also compiled against
// the userspace lifecycle fixture without a kernel, radio or network traffic.
void MarvellW8897Controller::detachWifi() {
    __atomic_store_n(&radioState,-1,__ATOMIC_RELEASE);
    if (!wifi) return;
    wifi->shutdown();
    if (wifiStarted) wifi->stop(this);
    if (wifiBound) IO80211Controller::detachInterface(wifi,false);
    if (wifiAttached) wifi->detach(this);
    wifiStarted=wifiBound=wifiAttached=false;
    OSSafeReleaseNULL(wifi);
}

bool MarvellW8897Controller::bindWifi(IONetworkInterface **out) {
    if (!out || *out || wifi || !workersReady() || isCommandProhibited(0)) return false;
    // MLAN signals core-ready on its link worker before accepting station requests.
    int state=MarvellW8897MlanHost::getPlan(fMlanContext,countryPlan.channels,countryPlan.country);
    if (state<0) return false;
    wifi=new OrchardInfra;
    if (!wifi) return false;
    __atomic_store_n(&radioState,state,__ATOMIC_RELEASE);
    auto bind=[&]() {
        if (!wifi->configure(this)) return false;
        wifi->setInterfaceRole(1);
        wifi->setInterfaceId(1);
        if (!(wifiAttached=wifi->attach(this)) ||
            !(wifiBound=IO80211Controller::attachInterface(wifi,this)) ||
            !IONetworkController::attachInterface(out,false)) return false;
        using Ether=IOSkywalkEthernetInterface::RegistrationInfo;
        using Net=IOSkywalkNetworkInterface::RegistrationInfo;
        static_assert(sizeof(Net)==sizeof(Ether) && sizeof(Net)==0x130,"Sequoia registration");
        Ether info{};
        if (!wifi->initRegistrationInfo(&info,1,sizeof(info)) || wifi->getInterfaceRole()!=1) return false;
        auto net=wifi->mExpansionData;
        auto ether=wifi->mExpansionData2;
        if (!net || !ether || net->fRegistrationInfo || ether->fRegistrationInfo) return false;
        // The two Skywalk owners each release their own registration, never alias them.
        auto a=static_cast<Net *>(IOMalloc(sizeof(Net)));
        if (!a) return false;
        auto b=static_cast<Ether *>(IOMalloc(sizeof(Ether)));
        if (!b) { IOFree(a,sizeof(Net)); return false; }
        memcpy(a,&info,sizeof(info));
        *b=info;
        net->fRegistrationInfo=a;
        ether->fRegistrationInfo=b;
        wifi->deferBSDAttach(true);
        if (isCommandProhibited(0)) return false;
        wifiStarted=wifi->start(this);
        return wifiStarted && !isCommandProhibited(0);
    };
    if (bind()) return true;
    if (*out) {
        IONetworkController::detachInterface(*out,false);
        (*out)->release();
        *out=nullptr;
    }
    detachWifi();
    return false;
}

IONetworkInterface *MarvellW8897Controller::createInterface() {
    auto port=new OrchardPort;
    if (port && !port->configure(this,wifi)) OSSafeReleaseNULL(port);
    return port;
}

bool OrchardPort::configure(IONetworkController *owner,OrchardInfra *station) {
    if (!station || !IOEthernetInterface::init(owner)) return false;
    station->retain();
    wifi=station;
    return true;
}

void OrchardPort::free() {
    __atomic_store_n(&bound,false,__ATOMIC_RELEASE);
    OSSafeReleaseNULL(wifi);
    IOEthernetInterface::free();
}

IOService *OrchardPort::getProvider() const {
    // The registry parent and getController() remain the physical controller.
    // Skywalk owns the live ifnet only between successful prepare and detach.
    if (__atomic_load_n(&bound,__ATOMIC_ACQUIRE)) return wifi;
    return IOEthernetInterface::getProvider();
}

IOReturn OrchardPort::attachToDataLinkLayer(IOOptionBits opts,void *parameter) {
    auto owner=OSDynamicCast(MarvellW8897Controller,getController());
    auto loop=owner ? owner->getWorkQueue() : nullptr;
    if (!wifi || !loop || loop!=wifi->queue || loop->onThread() || owner->isCommandProhibited(0) ||
        __atomic_load_n(&bound,__ATOMIC_ACQUIRE) || !setInterfaceSubType(3)) return kIOReturnNotReady;
    auto rc=IOEthernetInterface::attachToDataLinkLayer(opts,parameter);
    if (rc!=kIOReturnSuccess) return rc;
    rc=loop->runAction([](OSObject *object,void *,void *,void *,void *) -> IOReturn {
        auto self=static_cast<OrchardPort *>(object);
        auto fn=self->getIfnet();
        auto station=self->wifi;
        auto controller=OSDynamicCast(MarvellW8897Controller,self->getController());
        auto queue=station ? station->queue : nullptr;
        if (!fn || !queue || !controller || queue!=controller->getWorkQueue() ||
            !queue->inGate() || queue->onThread() || station->stopped || station->card!=controller ||
            controller->isCommandProhibited(0) || station->getBSDInterface()) return kIOReturnNotReady;
        const char *prefix=ifnet_name(fn);
        if (!prefix || strcmp(prefix,"en")) return kIOReturnNotReady;
        char bsd[IFNAMSIZ]{};
        int n=snprintf(bsd,sizeof(bsd),"%s%u",prefix,ifnet_unit(fn));
        IOEthernetAddress mac{};
        UInt8 builtIn=0;
        if (n<1 || size_t(n)>=sizeof(bsd) || controller->getHardwareAddress(&mac)!=kIOReturnSuccess ||
            !station->setProperty("built-in",&builtIn,1) || !station->setProperty("IOInterfaceName",bsd) ||
            !station->setProperty(kIOInterfaceUnit,ifnet_unit(fn),32) ||
            !station->setProperty(kIOInterfaceNamePrefix,prefix) ||
            !self->setProperty(kIOMACAddress,&mac,sizeof(mac))) return kIOReturnNotReady;
        auto status=station->prepareBSDInterface(fn,0);
        if (status || station->getBSDInterface()!=fn || controller->isCommandProhibited(0) || station->stopped) {
            if (station->getBSDInterface()==fn) station->finalizeBSDInterface(fn,0);
            return status ? status : kIOReturnNotReady;
        }
        __atomic_store_n(&self->bound,true,__ATOMIC_RELEASE);
        return kIOReturnSuccess;
    },this,nullptr,nullptr,nullptr,nullptr);
    if (rc) {
        IOEthernetInterface::detachFromDataLinkLayer(opts,parameter);
        return rc;
    }
    wifi->registerService();
    rc=wifi->online();
    // registerService() does not mean that the Wi-Fi queue accepted the
    // availability events or still owns the BSD port.
    if (rc || owner->isCommandProhibited(0) || !__atomic_load_n(&bound,__ATOMIC_ACQUIRE) ||
        !setProperty("OrchardStationReady",kOSBooleanTrue)) {
        if (__atomic_load_n(&bound,__ATOMIC_ACQUIRE)) detachFromDataLinkLayer(opts,parameter);
        return rc ? rc : kIOReturnNotReady;
    }
    return kIOReturnSuccess;
}

void OrchardPort::detachFromDataLinkLayer(IOOptionBits opts,void *parameter) {
    removeProperty("OrchardStationReady");
    if (__atomic_load_n(&bound,__ATOMIC_ACQUIRE) && wifi && wifi->queue) {
        auto finish=[](OSObject *object,void *,void *,void *,void *) -> IOReturn {
            auto self=static_cast<OrchardPort *>(object);
            auto fn=self->getIfnet();
            auto station=self->wifi;
            if (!station->queue->inGate()) return kIOReturnNotReady;
            if (fn && station->getBSDInterface()==fn) station->finalizeBSDInterface(fn,0);
            return kIOReturnSuccess;
        };
        if (wifi->queue->inGate()) finish(this,nullptr,nullptr,nullptr,nullptr);
        else wifi->queue->runAction(finish,this,nullptr,nullptr,nullptr,nullptr);
    }
    __atomic_store_n(&bound,false,__ATOMIC_RELEASE);
    IOEthernetInterface::detachFromDataLinkLayer(opts,parameter);
}
