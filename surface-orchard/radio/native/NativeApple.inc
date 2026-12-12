// SPDX-License-Identifier: GPL-2.0-only
// Sequoia 24.6 only. The station transport stays in the original Marvell controller.
#include <net/kpi_interface.h>
#include <net/if.h>
#include <kern/clock.h>

OSDefineMetaClassAndStructors(OrchardInfra,IO80211InfraProtocol)
OSDefineMetaClassAndStructors(OrchardPort,IOEthernetInterface)

bool MarvellW8897Controller::init(OSDictionary *properties) {
    wifiQueue=IO80211WorkQueue::workQueue();
    return wifiQueue && IO80211Controller::init(properties);
}

bool MarvellW8897Controller::prepareWifi() {
    // The Wi-Fi family requires a logger and a fault reporter during start.
    if (!wifiQueue || logs || snapshots) return false;
    constexpr char bundle[]="brainworks.driver.MarvellW8897";
    CCPipeOptions p{};
    p.log_data_type=1;
    p.pipe_size=0x200000;
    p.min_log_size_notify=0xccccc;
    p.notify_threshold=1000;
    strlcpy(p.directory_name,"WiFi",sizeof(p.directory_name));
    strlcpy(p.file_name,"Orchard",sizeof(p.file_name));
    strlcpy(p.name,"wlan0",sizeof(p.name));
    logs=CCPipe::withOwnerNameCapacity(this,bundle,"DriverLogs",&p);
    if (!logs || !(logsStarted=logs->CCPipe::startPipe())) return false;
    CCStreamOptions options{};
    auto stream=CCStream::withPipeAndName(logs,"Orchard",&options);
    logger=OSDynamicCast(CCLogStream,stream);
    if (!logger) { OSSafeReleaseNULL(stream); return false; }
    p={};
    p.pipe_type=0x200000001ULL;
    p.log_data_type=2;
    p.pipe_size=128;
    strlcpy(p.directory_name,"WiFi",sizeof(p.directory_name));
    strlcpy(p.file_name,"StateSnapshots",sizeof(p.file_name));
    strlcpy(p.name,"0",sizeof(p.name));
    snapshots=CCPipe::withOwnerNameCapacity(this,bundle,"StateSnapshots",&p);
    if (!snapshots || !(snapshotsStarted=snapshots->CCPipe::startPipe())) return false;
    options.stream_type=1;
    faultStream=CCStream::withPipeAndName(snapshots,"FaultReporter",&options);
    auto data=OSDynamicCast(CCDataStream,faultStream);
    if (!data || !(faults=CCFaultReporter::withStreamWorkloop(data,wifiQueue))) return false;
    reporter=IO80211FaultReporter::allocWithParams(faults);
    UInt8 builtIn=0;
    return reporter && setProperty("built-in",&builtIn,1) && setProperty("DriverKitDriver",kOSBooleanFalse);
}

void MarvellW8897Controller::free() {
    OSSafeReleaseNULL(reporter);
    OSSafeReleaseNULL(faults);
    OSSafeReleaseNULL(faultStream);
    OSSafeReleaseNULL(logger);
    if (snapshotsStarted) snapshots->CCPipe::stopPipe();
    if (logsStarted) logs->CCPipe::stopPipe();
    OSSafeReleaseNULL(snapshots);
    OSSafeReleaseNULL(logs);
    OSSafeReleaseNULL(wifiQueue);
    IO80211Controller::free();
}

void MarvellW8897Controller::detachWifi() {
    if (!wifi) return;
    wifi->shutdown();
    if (wifiStarted) wifi->stop(this);
    if (wifiBound) IO80211Controller::detachInterface(wifi,false);
    if (wifiAttached) wifi->detach(this);
    wifiStarted=wifiBound=wifiAttached=false;
    OSSafeReleaseNULL(wifi);
}

bool MarvellW8897Controller::bindWifi(IONetworkInterface **out) {
    if (!out || *out || wifi || !wifiQueue) return false;
    // MLAN signals core-ready on its link worker before accepting station requests.
    int state=MarvellW8897MlanHost::getPlan(fMlanContext,countryPlan.channels,countryPlan.country);
    if (state<0) return false;
    __atomic_store_n(&radioState,state,__ATOMIC_RELEASE);
    wifi=new OrchardInfra;
    if (!wifi) return false;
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
        wifiStarted=wifi->start(this);
        return wifiStarted;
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
    OSSafeReleaseNULL(wifi);
    IOEthernetInterface::free();
}

IOReturn OrchardPort::attachToDataLinkLayer(IOOptionBits opts,void *parameter) {
    auto owner=OSDynamicCast(MarvellW8897Controller,getController());
    auto loop=owner ? owner->getWorkQueue() : nullptr;
    if (!wifi || !loop || loop->onThread() || !setInterfaceSubType(3)) return kIOReturnNotReady;
    auto rc=IOEthernetInterface::attachToDataLinkLayer(opts,parameter);
    if (rc!=kIOReturnSuccess) return rc;
    rc=loop->runAction([](OSObject *object,void *,void *,void *,void *) -> IOReturn {
        auto self=static_cast<OrchardPort *>(object);
        auto fn=self->getIfnet();
        auto station=self->wifi;
        auto controller=OSDynamicCast(MarvellW8897Controller,self->getController());
        if (!fn || !station || !controller || !controller->getWorkQueue()->inGate()) return kIOReturnNotReady;
        char bsd[IFNAMSIZ]{};
        int n=snprintf(bsd,sizeof(bsd),"%s%u",ifnet_name(fn),ifnet_unit(fn));
        IOEthernetAddress mac{};
        UInt8 builtIn=0;
        if (n<1 || size_t(n)>=sizeof(bsd) || controller->getHardwareAddress(&mac)!=kIOReturnSuccess ||
            !station->setProperty("built-in",&builtIn,1) || !station->setProperty("IOInterfaceName",bsd) ||
            !station->setProperty(kIOInterfaceUnit,ifnet_unit(fn),32) ||
            !station->setProperty(kIOInterfaceNamePrefix,ifnet_name(fn)) ||
            !self->setProperty(kIOMACAddress,&mac,sizeof(mac))) return kIOReturnNotReady;
        return station->prepareBSDInterface(fn,0);
    },this,nullptr,nullptr,nullptr,nullptr);
    if (rc) IOEthernetInterface::detachFromDataLinkLayer(opts,parameter);
    else {
        wifi->registerService();
        wifi->online();
    }
    return rc;
}

static IOReturn versionString(apple80211_version_data *out,const char *s) {
    if (!out) return kIOReturnBadArgument;
    *out={};
    out->version=APPLE80211_VERSION;
    strlcpy(out->string,s,sizeof(out->string));
    out->string_len=static_cast<uint16_t>(strlen(out->string));
    return kIOReturnSuccess;
}

IOReturn MarvellW8897Controller::getDRIVER_VERSION(IO80211SkywalkInterface *,apple80211_version_data *p) {
    return versionString(p,"Surface Orchard WCL trial / MLAN");
}

IOReturn MarvellW8897Controller::getHARDWARE_VERSION(IO80211SkywalkInterface *,apple80211_version_data *p) {
    return versionString(p,"Marvell 88W8897 PCIe");
}

IOReturn MarvellW8897Controller::getCARD_CAPABILITIES(IO80211SkywalkInterface *,apple80211_capability_data *p) {
    if (!p) return kIOReturnBadArgument;
    *p={};
    p->version=APPLE80211_VERSION;
    p->capabilities[APPLE80211_CAP_AES_CCM/8]|=1<<(APPLE80211_CAP_AES_CCM%8);
    p->capabilities[APPLE80211_CAP_WPA2/8]|=1<<(APPLE80211_CAP_WPA2%8);
    return kIOReturnSuccess;
}

IOReturn MarvellW8897Controller::getPOWER(IO80211SkywalkInterface *,apple80211_power_data *p) {
    if (!p) return kIOReturnBadArgument;
    int state=__atomic_load_n(&radioState,__ATOMIC_ACQUIRE);
    if (state<0 || isCommandProhibited(0)) return kIOReturnNotReady;
    *p={};
    p->version=APPLE80211_VERSION;
    p->num_radios=1;
    p->power_state[0]=state ? APPLE80211_POWER_ON : APPLE80211_POWER_OFF;
    return kIOReturnSuccess;
}

IOReturn MarvellW8897Controller::setPOWER(IO80211SkywalkInterface *i,apple80211_power_data *p) {
    if (!p || !p->num_radios || p->num_radios>APPLE80211_MAX_RADIO || p->power_state[0]>1)
        return kIOReturnBadArgument;
    for (unsigned n=1;n<p->num_radios;++n)
        if (p->power_state[n]!=p->power_state[0]) return kIOReturnUnsupported;
    auto station=OSDynamicCast(OrchardInfra,i);
    if (!station || station!=wifi || isCommandProhibited(0)) return kIOReturnNotReady;
    return station->setRadio(p->power_state[0]==APPLE80211_POWER_ON);
}

IOReturn MarvellW8897Controller::getCOUNTRY_CODE(IO80211SkywalkInterface *,apple80211_country_code_data *p) {
    if (!p) return kIOReturnBadArgument;
    if (__atomic_load_n(&radioState,__ATOMIC_ACQUIRE)<0 || !countryPlan.known()) return kIOReturnNotReady;
    *p={};
    p->version=APPLE80211_VERSION;
    memcpy(p->cc,countryPlan.country,2);
    return kIOReturnSuccess;
}

IOReturn MarvellW8897Controller::setCOUNTRY_CODE(IO80211SkywalkInterface *i,apple80211_country_code_data *p) {
    if (!p) return kIOReturnBadArgument;
    apple80211_country_code_data current{};
    const auto rc=getCOUNTRY_CODE(i,&current);
    if (rc) return rc;
    return memcmp(p->cc,current.cc,2)==0 ? kIOReturnSuccess : kIOReturnUnsupported;
}

#include "NativeStation.inc"
