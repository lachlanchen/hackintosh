// SPDX-License-Identifier: GPL-2.0-only
// Use the real station state machine and host in one translation unit.
// Only the timer, controller shell and final message sink are substitutes.
namespace ScanWire {
static uint64_t now;
static uint64_t afterMS(unsigned ms) { return now+ms; }
static uint64_t continuousMS() { return now; }
static uint64_t mach_absolute_time() { return now; }
struct OSObject {};
struct IOTimerEventSource {
    bool armed=false;
    void cancelTimeout() { armed=false; }
    IOReturn setTimeoutMS(unsigned ms) {
        checkHost(ms==50 || ms==1000);
        armed=true;
        return kIOReturnSuccess;
    }
};
static apple80211_channel channelInfo(const orchard::wifi::ChannelPlan &,unsigned) {
    checkHost(false);
    return {};
}

struct MarvellW8897Controller {
    Lock firmware{};
    IOLock *fFirmwareLock=reinterpret_cast<IOLock *>(&firmware);
    Host::Context *fMlanContext=&host;
    int radioState=1;
    uint32_t counts[9]{};
    bool getMlanScanStatus(uint64_t *out) { return Host::getScanStatus(fMlanContext,out); }
    bool getMlanConnectStatus(uint64_t *out) { return Host::getConnectStatus(fMlanContext,out); }
    bool isCommandProhibited(int) const { return false; }
    void setProperty(const char *,const OSBoolean *) { checkHost(false); }
    void setProperty(const char *key,const void *p,size_t bytes) {
#ifdef ORCHARD_JOIN
        if (!strcmp(key,"OrchardJoinTotals")) {
            checkHost(!firmware.held && p && bytes==44);
            return;
        }
#endif
        checkHost(!firmware.held && !strcmp(key,"OrchardScanTotals") && bytes==sizeof(counts));
        memcpy(counts,p,bytes);
    }
};

struct OrchardInfra : OSObject {
#include "NativeState.inc"
#ifdef ORCHARD_JOIN
    void IOSleep(unsigned) { checkHost(false); }
    void setCurrentApAddress(ether_addr *) { checkHost(false); }
    IOReturn setLinkStateInternal(unsigned,unsigned,bool,unsigned) { checkHost(false); return kIOReturnError; }
#endif
    MarvellW8897Controller controller;
    IOTimerEventSource source;
    unsigned expected=0,seen=0,done=0,connected=0;
    uint8_t payload[7][2112]{};
    unsigned sizes[7]{};

    OrchardInfra() {
        card=&controller;
        timer=&source;
        stopped=false;
        checkHost(handle(Request::ready,nullptr)==kIOReturnSuccess);
    }

    // Independent byte offsets, not a copy of the producer's C++ struct.
    void expect(int signal,unsigned ch,const uint8_t *id,const uint8_t *body,unsigned n) {
        checkHost(expected<7 && n>=12 && n-12<=sizeof(payload[0])-64);
        checkHost(signal<0 && signal>=-127 && n>=14 && !body[12] && body[13]<=32 && n>=14u+body[13]);
        auto p=payload[expected];
        bzero(p,sizeof(payload[0]));
        p[0]=uint8_t(n-12);
        p[1]=uint8_t((n-12)>>8);
        p[4]=uint8_t(ch);
        p[5]=ch>14 ? 0xd0 : 0x10;
        memcpy(p+6,body+14,body[13]);
        p[38]=body[13];
        p[39]=uint8_t(ch);
        memcpy(p+41,id,6);
        p[48]=uint8_t(signal);
        p[49]=p[50]=p[51]=0xff;
        memcpy(p+56,body+8,4);
        p[60]=2;
        p[61]=0x40;
        memcpy(p+64,body+12,n-12);
        sizes[expected++]=64+n-12;
    }
};

bool OrchardInfra::notify(unsigned code,void *p,unsigned n) {
    checkHost(!controller.firmware.held && !scanLock.held && !connectLock.held && !stopped);
    switch (code) {
    case AirportWCL::ResetInterface:
    case AirportWCL::DriverAvailable:
        checkHost(!seen && !done);
        break;
    case 201:
        checkHost(phase==Phase::scanning && seen<expected && p && n==sizes[seen]);
        checkHost(!memcmp(payload[seen],p,n));
        ++seen;
        break;
    case 237:
        checkHost(phase==Phase::idle && seen==expected && n==4 && p);
        checkHost(*static_cast<IOReturn *>(p)==kIOReturnSuccess);
        ++done;
        break;
    case 211:
        checkHost(!connected++ && n==sizeof(AirportWCL::AssociationEvent));
        checkHost(host.authorized && host.published && !host.signalPhase && !up);
        checkHost(!static_cast<AirportWCL::AssociationEvent *>(p)->status);
        break;
    case 216:
        if (!up) {
            checkHost(connected++==5 && p && n==sizeof(AirportWCL::LinkStatusEvent));
            checkHost(!static_cast<AirportWCL::LinkStatusEvent *>(p)->up);
            checkHost(!host.associated && !host.authorized && !host.published);
            break;
        }
        checkHost(connected++==1 && up && n==sizeof(AirportWCL::LinkStatusEvent));
        checkHost(static_cast<AirportWCL::LinkStatusEvent *>(p)->up);
        break;
    case 203: {
        checkHost(connected==6 && !up && p && n==sizeof(AirportWCL::DeauthEvent));
        auto down=static_cast<AirportWCL::DeauthEvent *>(p);
        checkHost(down->reason==3 && down->disassociation && !memcmp(down->bssid,bssid,6));
        connected=0;
        break;
    }
    case 212:
        checkHost(connected++==2 && up && n==sizeof(AirportWCL::FirstBeaconEvent));
        checkHost(!memcmp(static_cast<AirportWCL::FirstBeaconEvent *>(p)->peer.bssid,bssid,6));
        break;
    case 213:
        checkHost(connected++==3 && up && n==sizeof(AirportWCL::ConnectionEvent));
        checkHost(!static_cast<AirportWCL::ConnectionEvent *>(p)->peers[0].driverStatus);
        break;
    case 39:
        checkHost(connected++==4 && up && n==sizeof(AirportWCL::SequoiaLqmUpdate));
        checkHost(static_cast<AirportWCL::SequoiaLqmUpdate *>(p)->rssi==-47);
        break;
    default: checkHost(false);
    }
    return true;
}

#ifdef ORCHARD_JOIN
// AddressAgent and BSD are exercised separately in native_station.
bool OrchardInfra::addressReady() { return true; }
#endif
#pragma push_macro("OSDynamicCast")
#undef OSDynamicCast
#define OSDynamicCast(t,p) static_cast<t *>(p)
#include "NativeFlow.inc"
#pragma pop_macro("OSDynamicCast")
} // namespace ScanWire
