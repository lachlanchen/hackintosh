// SPDX-License-Identifier: GPL-2.0-only
// Sequoia 24.6 only. The station transport stays in the original Marvell controller.
#include <net/kpi_interface.h>
#include <net/if.h>
#include <kern/clock.h>

OSDefineMetaClassAndStructors(OrchardInfra,IO80211InfraProtocol)
OSDefineMetaClassAndStructors(OrchardPort,IOEthernetInterface)

bool MarvellW8897Controller::init(OSDictionary *properties) {
    return acquireWorkers() && IO80211Controller::init(properties);
}

bool MarvellW8897Controller::prepareWifi() {
    // The Wi-Fi family requires a logger and a fault reporter during start.
    if (!workersReady() || logs || snapshots) return false;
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
    releaseWorkers();
    IO80211Controller::free();
}

#include "NativeBinding.inc"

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
