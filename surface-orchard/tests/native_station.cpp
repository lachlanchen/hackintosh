// SPDX-License-Identifier: GPL-2.0-only
// Drive the production gated station code, with no radio or kernel dependencies.
#include "NativeScan.hpp"
#ifdef ORCHARD_HOTSPOT_TEST
#include "native_hotspot.hpp"
#endif
#include <cassert>
#include <cstdio>
#include <vector>

using namespace orchard::wifi;
using IOReturn=int;
enum { kIOReturnSuccess, kIOReturnBadArgument, kIOReturnBusy, kIOReturnError,
    kIOReturnUnsupported, kIOReturnNotFound, kIOReturnNotReady, kIOReturnOffline,
    kIOReturnTimeout, kIOReturnAborted, kIOReturnNoResources };
enum { APPLE80211_VERSION=1, APPLE80211_UNIT_DBM=0, kOSBooleanTrue=1 };
struct apple80211_channel_data { int version; unsigned channel; };
struct apple80211_rssi_data { int version,num_radios,rssi_unit,rssi[4],aggregate_rssi; };
struct OSObject {};
struct IO80211WorkQueue {};
struct IOTimerEventSource {
    unsigned wait=0;
    bool fail=false;
    void cancelTimeout() { wait=0; }
    int setTimeoutMS(unsigned ms) { wait=ms; return fail; }
};
static unsigned channelInfo(const ChannelPlan &plan,unsigned ch) { assert(plan.allowed(ch)); return ch; }
static uint64_t nowMS;
static uint64_t afterMS(unsigned ms) { return nowMS+ms; }
static uint64_t mach_absolute_time() { return nowMS; }
static uint64_t continuousMS() { return nowMS; }
#define OSDynamicCast(t,p) static_cast<t *>(p)
static unsigned nextLockDelay;
static void IOLockLock(bool *v) {
    assert(!*v);
    nowMS+=nextLockDelay;
    nextLockDelay=0;
    *v=true;
}
static void IOLockUnlock(bool *v) { assert(*v); *v=false; }

struct Radio {
    Beacon ap{};
    uint64_t scan[4]{},join[4]{};
    unsigned count=1,starts=0,leaves=0,visible=0,signal=0,cancels=0;
    int rssi=0,reply=-1,power=-1;
    unsigned powerPolls=0, powerDelay=0, powerSets=0;
    bool unavailable=false, leaveBusy=false;
    bool valid=true,preserved=false;
#ifdef ORCHARD_JOIN
    int addressReply=0;
    unsigned writes=0,polls=0;
#endif
};
namespace MarvellW8897MlanHost {
#ifdef ORCHARD_JOIN
unsigned requestAddress(Radio *r,const uint8_t *requested) {
    assert(address(requested));
    if (r->unavailable) return 1;
    ++r->writes;
    return 0;
}
int addressResult(Radio *r) {
    ++r->polls;
    return r->addressReply;
}
#endif
unsigned requestScan(Radio *r,const uint8_t *,unsigned,const Sweep *s) {
    assert((s->types[36] || s->types[6]) && !s->types[2]);
    if (r->unavailable) return 1;
    r->preserved=s->preserve;
    r->scan[0]=1;
    r->scan[2]=0;
    return 0;
}
bool copyBeacon(Radio *r,unsigned i,Beacon &b,unsigned &count) {
    if (i<r->count) b=r->ap;
    count=r->count;
    return r->valid;
}
unsigned requestConnect(Radio *r,const uint8_t *ssid,unsigned n,const uint8_t *,unsigned key,
#ifdef ORCHARD_CONFIRM
                        const uint8_t *bssid,unsigned channel) {
    assert(channel==r->ap.meta.channel);
#else
                        const uint8_t *bssid) {
#endif
    assert(n==4 && !memcmp(ssid,"test",4) && !memcmp(r->ap.meta.bssid,bssid,6));
    assert(key==0 || key==32);
    ++r->starts;
    r->join[0]=1;
    return 0;
}
unsigned disconnect(Radio *r) { assert(r->join[3]); ++r->leaves; return r->leaveBusy ? 1 : 0; }
unsigned requestPower(Radio *r,bool on) {
    assert(!r->join[3]);
    if (r->unavailable) return 1;
    ++r->powerSets;
    r->power=on;
    return 0;
}
int powerResult(Radio *r) { ++r->powerPolls; nowMS+=r->powerDelay; return r->reply; }
void cancelBeforeAssociation(Radio *r) { ++r->cancels; }
int beaconSignal(Radio *r,bool query) { r->signal+=query; return r->rssi; }
bool publishLink(Radio *r,const uint8_t *a) {
    assert(!memcmp(a,r->ap.meta.bssid,6) && r->join[3] && r->rssi<0);
    ++r->visible;
    return true;
}
}
struct MarvellW8897Controller {
    int radioState=1;
#ifdef ORCHARD_PEER_START
    unsigned primes=0;
    void primePeer(void *station) {
        assert(station && !locked && radioState==1);
        ++primes;
    }
#endif
    bool locked=false,failed=false;
    bool *fFirmwareLock=&locked;
    Radio radio;
    Radio *fMlanContext=&radio;
    bool getMlanScanStatus(uint64_t *out) { memcpy(out,radio.scan,sizeof(radio.scan)); return true; }
    bool getMlanConnectStatus(uint64_t *out) { memcpy(out,radio.join,sizeof(radio.join)); return true; }
    bool isCommandProhibited(int) const { return false; }
    void setProperty(const char *,int) { failed=true; }
    uint32_t counts[9]{};
#ifdef ORCHARD_TOGGLE
    uint32_t powers[12]{};
#endif
    void setProperty(const char *key,const void *p,size_t bytes) {
#ifdef ORCHARD_TOGGLE
        if (!strcmp(key,"OrchardPowerTotals")) {
            assert(!locked && bytes==sizeof(powers) && p);
            memcpy(powers,p,bytes);
            return;
        }
#endif
#ifdef ORCHARD_JOIN
        if (!strcmp(key,"OrchardJoinTotals")) { assert(!locked && bytes==44 && p); return; }
#endif
        assert(!locked && !strcmp(key,"OrchardScanTotals") && bytes==sizeof(counts));
        memcpy(counts,p,bytes);
    }
};
#ifdef ORCHARD_JOIN
struct ether_addr { uint8_t bytes[6]; };
struct apple80211_low_latency_info { uint32_t word; };
struct apple80211_rate_set_data { uint8_t bytes[188]; };
struct apple80211_mcs_index_set_data { uint8_t bytes[16]; };
struct apple80211_extended_bss_info { uint8_t bytes[480]; };
struct apple80211_wcl_update_link_state { uint8_t bytes[16]; };
struct apple80211_fastlane { uint8_t bytes[2]; };
enum { kIO80211NetworkLinkDown=1,kIO80211NetworkLinkUp };
static int ifnet_lladdr_copy_bytes(ether_addr *p,void *out,size_t n) {
    assert(n==sizeof(*p));
    memcpy(out,p,n);
    return 0;
}
#endif
struct OrchardInfra : OSObject {
#include "NativeState.inc"
#ifdef ORCHARD_JOIN
    ether_addr agent{}, port{};
    bool attachedPort=true, rejectChange=false;
    ether_addr *getBSDInterface() { return attachedPort ? &port : nullptr; }
    IOReturn getHardwareAddress(ether_addr *out) { *out=agent; return kIOReturnSuccess; }
    void setLinkLayerAddress(ether_addr *p) { assert(announcing); if (!rejectChange) port=*p; }
    IOReturn setMacAddress(ether_addr &);
    IOReturn getWCL_LOW_LATENCY_INFO(apple80211_low_latency_info *);
    IOReturn getWCL_EXTENDED_BSS_INFO(apple80211_extended_bss_info *);
    IOReturn setWCL_LINK_STATE_UPDATE(apple80211_wcl_update_link_state *);
    IOReturn setWCL_UPDATE_FAST_LANE(apple80211_fastlane *);
    unsigned linkStatus=0;
    ether_addr peer{};
    void setCurrentApAddress(ether_addr *p) { peer=p ? *p : ether_addr{}; }
    IOReturn setLinkStateInternal(unsigned value,unsigned,bool delay,unsigned ms) {
        assert(delay==(ms!=0) && !card->locked);
        linkStatus=value;
        return kIOReturnSuccess;
    }
    void IOSleep(unsigned ms) { assert(!card->locked && ms==1); nowMS+=ms; }
#endif
    std::vector<unsigned> events;
#ifdef ORCHARD_LATE_NOTICE_TEST
    unsigned optionalNotices=0;
    bool shutdownInNotice=false;
#endif
#ifdef ORCHARD_TOGGLE
    bool offOnLinkDown=false;
#endif
    unsigned rejected=0;
    int finalScan=-1,finalJoin=-1;
    void step(unsigned ms=50) { nowMS+=ms; tick(this,timer); }
};
#ifdef ORCHARD_LATE_NOTICE_TEST
bool OrchardInfra::notify(unsigned code,void *p,unsigned n,bool required) {
#else
bool OrchardInfra::notify(unsigned code,void *p,unsigned n) {
#endif
    assert(card && !card->locked && !stopped);
    events.push_back(code);
#ifdef ORCHARD_LATE_NOTICE_TEST
    if (!required) {
        assert(++optionalNotices==1 && code==AirportWCL::DriverAvailable);
        assert(n==sizeof(AirportWCL::DriverAvailability) && p && !up && phase==Phase::idle);
        auto &record=*static_cast<AirportWCL::DriverAvailability *>(p);
        assert(record.version==3 && record.available && record.reason==0xe0821803);
        assert(firstNotice==FirstNotice::closed);
        bool on=true;
        announcing=true;
        assert(handle(Request::power,&on)==kIOReturnBusy);
        if (shutdownInNotice) assert(!handle(Request::shutdown,nullptr));
        announcing=false;
        return code!=rejected;
    }
#endif
#ifdef ORCHARD_TOGGLE
    if (offOnLinkDown && code==AirportWCL::LinkStatus && !up) {
        announcing=true;
        bool off=false;
        assert(!handle(Request::power,&off) && offAfterLeave && !card->radio.powerSets);
        assert(handle(Request::scan,nullptr)==kIOReturnBusy);
        announcing=false;
        offOnLinkDown=false;
    }
#endif
    if (rejected && rejected==code) noticeFailed=true;
    if (code==AirportWCL::ScanDone) {
        assert(n==sizeof(int));
        finalScan=*static_cast<int *>(p);
    }
    if (code==AirportWCL::ConnectComplete) {
        assert(n==sizeof(AirportWCL::ConnectionEvent));
        finalJoin=static_cast<AirportWCL::ConnectionEvent *>(p)->peers[0].driverStatus;
    }
    return code!=rejected;
}
#ifdef ORCHARD_JOIN
IOReturn OrchardInfra::call(Request r,void *p) { return handle(r,p); }
#include "StationApple.inc"
#endif
#include "NativeFlow.inc"

using Cmd=OrchardInfra::Request;
using Phase=OrchardInfra::Phase;
struct Fixture {
    IOTimerEventSource timer;
    MarvellW8897Controller controller;
    Radio &radio=controller.radio;
    OrchardInfra sta;
    uint8_t request[0x1550]{}, join[0x2cc]{};
    Fixture() {
        nowMS=200;
        const uint8_t addr[]={2,0,0,0,0,1}, name[]={'t','e','s','t'};
        const uint8_t body[]={0,0,0,0,0,0,0,0,100,0,1,0,0,4,'t','e','s','t'};
        assert(parse(radio.ap,addr,name,4,36,-62,body,sizeof(body)));
        sta.card=&controller;
        sta.timer=&timer;
        sta.stopped=false;
        sta.plan.channels[36]=1;
        assert(!sta.handle(Cmd::ready,nullptr));
        assert(sta.events.size()==2 && sta.events.back()==AirportWCL::DriverAvailable);
        request[0x40]=1;
        // Existing join fixtures start with a single completed channel 36 scan.
        sta.window.firstMS=nowMS;
        sta.window.visible.channelCount=1;
        sta.window.visible.channels[4]=16;
        sta.window.valid=true;
        join[0x10]=1;
        join[0x1c]=4;
        memcpy(join+0x20,name,4);
        join[0x214]=1;
        memcpy(join+0x21c,addr,6);
    }
    void associate() {
        assert(!sta.handle(Cmd::join,join) && radio.starts==1);
        assert(sta.handle(Cmd::scan,request)==kIOReturnBusy);
        radio.join[0]=11; radio.join[3]=1;
        sta.step();
        assert(!sta.up && sta.finalJoin<0 && !radio.visible);
    }
    void batch(uint8_t channel,unsigned raw=1) {
        request[0x54]=1;
        request[0x5c]=channel;
        assert(!sta.handle(Cmd::scan,request));
        assert(!sta.window.valid);
        radio.scan[0]=radio.scan[2]=2;
        radio.scan[3]=raw;
        sta.step(1200);
    }
};

#ifdef ORCHARD_JOIN
static void linkUpdates() {
    Fixture f;
    auto &s=f.sta;
    s.target=f.radio.ap;
    struct { unsigned before; apple80211_extended_bss_info value; unsigned after; } out{123,{},456};
    assert(s.getWCL_EXTENDED_BSS_INFO(&out.value)==kIOReturnNotReady);
    s.publishing=true;
    assert(s.getWCL_EXTENDED_BSS_INFO(nullptr)==kIOReturnBadArgument);
    auto &b=s.target;
    auto append=[&](const uint8_t *ie,size_t n) {
        assert(n<=sizeof(b.elements)-b.meta.ieLength);
        memcpy(b.elements+b.meta.ieLength,ie,n);
        b.meta.ieLength+=n;
    };
    uint8_t rates[]={1,4,0x8c,18,24,0xff,50,3,0x98,108,0};
    uint8_t ht[]={45,26,0,0,0,0xff,0xf0,0,0,0,0,0,0,0,0xff,0,0,0,0,0,0,0,0,0,0,0,0,0};
    uint8_t vht[]={191,12,0,0,0,0,0,0,0,0,0xf0,0xff,0,0};
    append(rates,sizeof(rates)); append(ht,sizeof(ht)); append(vht,sizeof(vht));
    assert(!s.getWCL_EXTENDED_BSS_INFO(&out.value));
    const auto p=out.value.bytes;
    assert(out.before==123 && out.after==456 && p[4]==4 && p[12]==12 && p[16]==1);
    assert(p[24]==18 && p[36]==24 && p[40]==1 && p[48]==108);
    assert(p[188]==1 && p[192]==0xff && p[193]==0xf0 && p[201]==0x1f && !p[202]);
    assert(p[204]==1 && p[208]==0xf0 && p[209]==0xff && p[212]==1 && p[216]==0xff);
    assert(!p[220] && !p[221] && !p[479]);
    uint8_t security[]={48,20,1,0,0,15,172,4,1,0,0,15,172,4,1,0,0,15,172,2,0,0};
    append(security,sizeof(security));
    b.meta.capability|=16;
    assert(!s.getWCL_EXTENDED_BSS_INFO(&out.value) && !memcmp(p+221,security,sizeof(security)));
#ifdef ORCHARD_HOTSPOT_TEST
    b.meta.ieLength-=sizeof(security);
    append(dualPersonal,sizeof(dualPersonal));
    assert(!s.getWCL_EXTENDED_BSS_INFO(&out.value) && !memcmp(p+221,dualPersonal,sizeof(dualPersonal)));
    b.meta.ieLength-=sizeof(dualPersonal);
    append(security,sizeof(security));
#endif
    const unsigned size=b.meta.ieLength;
    for (unsigned i=1;i<=sizeof(security);++i) {
        b.meta.ieLength=size-i;
        assert(s.getWCL_EXTENDED_BSS_INFO(&out.value)==kIOReturnError);
    }
    b.meta.ieLength=size;
    append(security,sizeof(security));
    assert(s.getWCL_EXTENDED_BSS_INFO(&out.value)==kIOReturnError);
    assert(out.before==123 && out.after==456);
    apple80211_fastlane qos{};
    assert(!s.setWCL_UPDATE_FAST_LANE(&qos) && !s.fastLaneAdvertised);
    qos.bytes[0]=1;
    assert(s.setWCL_UPDATE_FAST_LANE(&qos)==kIOReturnBadArgument);
    qos.bytes[1]=1;
    assert(!s.setWCL_UPDATE_FAST_LANE(&qos) && s.fastLaneAdvertised);
    apple80211_wcl_update_link_state msg{};
    msg.bytes[6]=msg.bytes[7]=msg.bytes[8]=1;
    assert(s.setWCL_LINK_STATE_UPDATE(&msg)==kIOReturnNotReady && !s.linkStatus);
    memcpy(msg.bytes,b.meta.bssid,6);
    assert(!s.setWCL_LINK_STATE_UPDATE(&msg) && s.linkStatus==kIO80211NetworkLinkUp);
    assert(!memcmp(&s.peer,b.meta.bssid,6));
    msg.bytes[6]=0; msg.bytes[12]=45;
    assert(!s.setWCL_LINK_STATE_UPDATE(&msg) && s.linkStatus==kIO80211NetworkLinkDown);
    assert(!address(s.peer.bytes));
    msg.bytes[6]=2;
    assert(s.setWCL_LINK_STATE_UPDATE(&msg)==kIOReturnBadArgument);
    s.publishing=false;
    msg.bytes[6]=1;
    assert(s.setWCL_LINK_STATE_UPDATE(&msg)==kIOReturnNotReady);
    puts("WCL link: 480-byte BSS, bounded rates and RSN, AP policy, address and state transitions passed.");
}

static void preflight() {
    ether_addr factory{{0x00,1,2,3,4,5}}, local{{0x02,6,7,8,9,10}};
    for (unsigned issue=0;issue<15;++issue) {
        Fixture f;
        auto &s=f.sta;
        memcpy(s.mac,&factory,6);
        memcpy(s.activeMac,s.mac,6);
        s.port=s.agent=factory;
        struct { unsigned before; apple80211_low_latency_info value; unsigned after; } data{17,{9},34};
        assert(s.getWCL_LOW_LATENCY_INFO(nullptr)==kIOReturnBadArgument);
        assert(!s.getWCL_LOW_LATENCY_INFO(&data.value) && !data.value.word);
        assert(data.before==17 && data.after==34 && s.joins.latency==1);
        assert(!s.setMacAddress(factory) && !f.radio.writes);
        if (issue<=2) {
            ether_addr invalid{};
            if (issue==1) invalid.bytes[0]=3;
            if (issue==2) invalid.bytes[0]=4;
            assert(s.setMacAddress(invalid)==kIOReturnBadArgument && !f.radio.writes);
            continue;
        }
        if (issue==3) s.up=true;
        if (issue==4) s.phase=Phase::scanning;
        if (issue==5) s.announcing=true;
        if (issue==6) f.radio.unavailable=true;
        if (issue<=6) {
            assert(s.setMacAddress(local)==kIOReturnBusy && !f.radio.writes);
            continue;
        }
        if (issue==7 || issue==8) {
            f.radio.addressReply=issue==7 ? -1 : -2;
            assert(s.setMacAddress(local)==(issue==7 ? kIOReturnTimeout : kIOReturnError));
            assert(s.phase==Phase::failed && s.joins.faults==1 && f.radio.polls<=400);
            assert(!memcmp(s.activeMac,&factory,6) && !s.window.valid);
            f.radio.addressReply=0;
            assert(s.setMacAddress(local)==kIOReturnNotReady && f.radio.writes==1);
            assert(s.handle(Cmd::join,f.join)==kIOReturnNotReady && !f.radio.starts);
            continue;
        }
        assert(!s.setMacAddress(local) && !s.setMacAddress(local) && f.radio.writes==1);
        assert(s.joins.verified==1 && !memcmp(&factory,s.mac,6) && !memcmp(&local,s.activeMac,6));
        if (issue!=9) s.agent=local;
        if (issue==10) s.attachedPort=false;
        if (issue==11) s.rejectChange=true;
        if (issue<=11) {
            assert(s.handle(Cmd::join,f.join)==kIOReturnNotReady && !f.radio.starts);
            assert(s.joins.step==uint32_t(OrchardInfra::Step::identity));
            continue;
        }
        if (issue==12) {
            assert(!s.setMacAddress(factory) && f.radio.writes==2);
            s.agent=factory;
        }
        if (issue==13) s.port=local;
        assert(!s.handle(Cmd::join,f.join) && s.joins.submitted==1 && f.radio.starts==1);
        assert(!memcmp(s.activeMac,&s.port,6));
        if (issue==14) {
            s.agent=factory;
            s.completeJoin(kIOReturnSuccess);
            assert(!s.joins.connected && !f.radio.visible && s.phase==Phase::canceling);
        }
    }
    puts("WCL preflight: latency envelope, 15 identity, timeout, readback and link guards passed.");
}
#endif

#ifdef ORCHARD_SESSION
static void partialScans() {
    for (unsigned fault=0;fault<=20;++fault) {
        Fixture f;
        auto &r=f.radio;
        auto &s=f.sta;
        s.plan.channels[6]=1;
        if (fault==1) r.count=2;
        if (fault==2) s.rejected=AirportWCL::ScanResult;
        if (fault==3) s.rejected=AirportWCL::ScanDone;
        f.batch(36,r.count);
        s.rejected=0;
        // After a new pass, the last MLAN table has no row for the
        // earlier network. WCL can still select it from its own cache.
        nowMS+=11000;
        r.count=0;
        f.batch(fault==4 ? 36 : 6,0);
        assert(!r.preserved);
        if (fault==5) nowMS+=49000;
        if (fault==6) s.plan.channels[36]=0;
        if (fault==7) f.join[0x21d]^=1;
        if (fault==8) f.join[0x22]^=1;
        if (fault==9) f.join[20]=8;
        if (fault==10) {
            auto other=r.ap;
            for (unsigned i=0;i<StationHistory::capacity;++i) {
                other.meta.bssid[1]=uint8_t(i+1);
                s.history.posted(other,nowMS);
            }
            assert(s.history.overflow);
        }
        const auto rc=s.handle(Cmd::join,f.join);
        if (fault && fault<=10) {
            assert(rc && !r.starts && !r.visible);
            continue;
        }
        assert(!rc && r.starts==1 && s.fromHistory && !s.target.meta.ieLength);
        r.join[0]=11;
        r.join[3]=1;
        r.rssi=-48;
        r.count=1;
        if (fault==11) r.count=0;
        if (fault==12) r.count=2;
        if (fault==13) r.count=MaxSites+1;
        if (fault==14) r.ap.meta.ssid[1]^=1;
        if (fault==15) r.ap.meta.bssid[1]^=1;
        if (fault==16) r.ap.meta.channel=6;
        if (fault==17) r.ap.meta.channelSpec=0;
        if (fault==18) r.ap.meta.capability|=0x10;
        if (fault==19) r.valid=false;
        if (fault==20) s.plan.channels[36]=0;
        s.step();
        if (fault) {
            assert(!s.up && !r.visible && r.cancels==1 && s.finalJoin==kIOReturnOffline);
        } else {
            assert(s.up && r.visible==1 && !s.finalJoin && s.target.meta.rssi==-48);
            assert(s.target.meta.ieLength==r.ap.meta.ieLength && s.target.meta.ieLength);
            assert(!memcmp(s.target.elements,r.ap.elements,r.ap.meta.ieLength));
        }
    }
    puts("Partial scan: fresh confirmation required; 10 invalid hints and 10 changed readbacks blocked.");
}
#endif

#ifdef ORCHARD_RECOVERY
static void recovery() {
    bool off=false,on=true;
    for (unsigned scenario=0;scenario<7;++scenario) {
        Fixture f;
        auto &s=f.sta;
        assert(!s.handle(Cmd::scan,f.request));
        assert(!s.handle(Cmd::power,&off) && s.offAfterScan && f.radio.power<0);
        assert(!s.handle(Cmd::power,&off));
        if (scenario==1) {
            assert(!s.handle(Cmd::power,&on) && !s.offAfterScan);
        } else if (scenario==2 || scenario==3) {
            assert(!s.handle(Cmd::abort,nullptr) && s.finalScan==kIOReturnAborted);
            s.step();
            assert(s.phase==Phase::idle && s.offAfterScan && f.timer.wait==50 && f.radio.power<0);
            assert(s.handle(Cmd::join,f.join)==kIOReturnBusy && !f.radio.starts);
            assert(s.handle(Cmd::scan,f.request)==kIOReturnBusy);
        } else if (scenario==4) {
            assert(!s.handle(Cmd::shutdown,nullptr) && !s.offAfterScan && !f.timer.wait);
            continue;
        }
        if (scenario==3 || scenario==5) {
            s.step(20000);
            assert(!s.offAfterScan && f.radio.power<0 && f.controller.radioState==1);
            continue;
        }
        f.radio.scan[0]=f.radio.scan[2]=2;
        f.radio.scan[3]=1;
        f.radio.unavailable=scenario==6;
        s.step();
        if (scenario==1) {
            assert(s.window.valid && f.radio.power<0 && s.phase==Phase::idle);
            continue;
        }
        if (scenario==6) {
            assert(s.offAfterScan && f.radio.power<0);
            f.radio.unavailable=false;
            s.step();
        }
        assert(!s.window.valid && s.finalScan==kIOReturnAborted);
        assert(!s.offAfterScan && s.phase==Phase::power && f.radio.power==0);
        f.radio.reply=0;
        s.step();
        assert(s.phase==Phase::idle && !f.controller.radioState);
    }
    Fixture f;
    auto &s=f.sta;
    for (const unsigned delay:{5000,30000,120000,300000,300000}) {
        f.batch(36);
        assert(!s.handle(Cmd::join,f.join));
        f.radio.join[0]=12;
        s.step();
        const uint64_t start=nowMS;
        s.step();
        assert(s.phase==Phase::idle && !s.up);
        const auto before=f.radio.starts;
        nowMS=start+delay-1;
        assert(s.handle(Cmd::join,f.join)==kIOReturnBusy && f.radio.starts==before);
        assert(s.joins.step==unsigned(OrchardInfra::Step::cooldown));
        ++nowMS;
        assert(!s.retries.waiting(f.join+0x21c,nowMS));
    }
    // A different BSSID may be selected even when the previous one is cooling down.
    s.retries.fail(f.join+0x21c,nowMS);
    ++f.join[0x221];
    ++f.radio.ap.meta.bssid[5];
    f.batch(36);
    assert(!s.handle(Cmd::join,f.join) && f.radio.starts==6);
    assert(!s.handle(Cmd::leave,nullptr) && !s.retries.waiting(f.join+0x21c,nowMS));
    puts("Recovery: repeated failures back off per AP; scan abort, power-off and reversal tested.");
}

static void disconnectThenOff() {
    Fixture f;
    auto &s=f.sta;
    f.associate();
    f.radio.rssi=-72;
    s.step();
    bool off=false;
    assert(s.up && !s.handle(Cmd::leave,nullptr));
    const auto result=s.handle(Cmd::power,&off);
#ifdef ORCHARD_TOGGLE
    assert(!result && s.offAfterLeave && f.radio.leaves==1 && !f.radio.powerSets);
    const auto limit=s.deadline;
    s.step(50);
    assert(!s.handle(Cmd::power,&off) && s.deadline==limit);
    f.radio.join[3]=0;
    f.radio.unavailable=true;
    s.step();
    assert(!s.up && s.offAfterLeave && f.timer.wait==50 && !f.radio.powerSets);
    f.radio.unavailable=false;
    s.step();
    assert(!s.offAfterLeave && f.radio.powerSets==1 && f.radio.power==0);
    assert(f.controller.radioState==-1 && s.phase==Phase::power);
    f.radio.reply=0;
    s.step();
    assert(!f.controller.radioState && f.radio.powerPolls==1 && s.phase==Phase::idle);
    const uint32_t expected[]={1,2,0,0,1,0,1,1,0,0,0,0};
    assert(!memcmp(f.controller.powers,expected,sizeof(expected)));
    puts("Disconnect before Off: one leave, one radio SET and confirmed GET.");
#else
    assert(result==kIOReturnBusy && !s.offAfterLeave);
    f.radio.join[3]=0;
    s.step();
    assert(!s.up && !f.radio.powerSets && f.controller.radioState==1);
    puts("Reproduced binding-12: Off during disconnect returns busy and leaves the radio on.");
#endif
}
#endif

#ifdef ORCHARD_TOGGLE
static void powerDrains() {
    bool off=false,on=true;
    unsigned cases=0,completed=0;
    {
        Fixture f;
        nextLockDelay=4000;
        assert(f.sta.handle(Cmd::power,&off)==kIOReturnTimeout);
        assert(!f.radio.powerSets && f.sta.phase==Phase::idle && f.controller.radioState==1);
    }
    {
        Fixture f;
        auto &s=f.sta;
        f.associate();
        f.radio.rssi=-72;
        s.step();
        assert(!s.handle(Cmd::leave,nullptr));
        s.offOnLinkDown=true;
        f.radio.join[3]=0;
        nextLockDelay=4000;
        // SET itself expired even though the original drain still had time.
        s.step(50);
        assert(!s.offOnLinkDown && !f.radio.powerSets && s.toggles.failed==1);
        assert(!s.toggles.expired && !s.offAfterLeave && f.controller.radioState==1);
    }
    for (bool late:{false,true}) {
        Fixture f;
        auto &s=f.sta;
        f.associate();
        f.radio.rssi=-72;
        s.step();
        assert(!s.handle(Cmd::leave,nullptr));
        s.offOnLinkDown=true;
        f.radio.join[3]=0;
        nextLockDelay=late ? 10 : 9;
        s.step(5990);
        assert(!s.offOnLinkDown && f.radio.powerSets==unsigned(!late));
        assert(s.toggles.expired==unsigned(late) && !s.offAfterLeave);
    }
    for (bool leaveFirst:{false,true}) {
        for (unsigned down:{0,1,50,5800,5999,6000,6001}) {
            for (unsigned release:{0,50,5999,6000,6001}) {
                for (unsigned action=0;action<4;++action) {
                    Fixture f;
                    auto &s=f.sta;
                    f.associate();
                    f.radio.rssi=-72;
                    s.step();
                    if (leaveFirst) assert(!s.handle(Cmd::leave,nullptr));
                    assert(!s.handle(Cmd::power,&off));
                    const auto bound=s.offDeadline;
                    assert(bound==nowMS+6000 && s.phase==Phase::leaving);
                    assert(!s.handle(Cmd::power,&off) && s.offDeadline==bound);
                    if (action==1) assert(!s.handle(Cmd::power,&on));
                    if (action==2) assert(!s.handle(Cmd::shutdown,nullptr));
                    if (action==3) f.timer.fail=true;
                    f.radio.unavailable=release>down;
                    f.radio.join[3]=0;
                    s.step(down);
                    if (f.radio.unavailable) {
                        f.radio.unavailable=false;
                        s.step(release-down);
                    }
                    const bool valid=!action && down<6000 && release<6000;
                    assert(f.radio.leaves==1 && f.radio.powerSets==unsigned(valid));
                    assert(!s.offAfterLeave && !s.offAfterScan);
                    if (valid) {
                        assert(f.controller.radioState==-1 && s.phase==Phase::power);
                        f.radio.reply=0;
                        s.step();
                        assert(f.controller.radioState==0 && s.toggles.confirmedOff==1);
                        ++completed;
                    } else {
                        assert(f.controller.radioState==1 && !s.toggles.confirmedOff);
                        if (!action) assert(s.toggles.expired==1);
                        if (action==1) assert(s.toggles.reversed==1);
                        if (action==2) assert(s.stopped && !f.timer.wait);
                    }
                    ++cases;
                }
            }
        }
    }
    for (unsigned action=0;action<4;++action) {
        Fixture f;
        auto &s=f.sta;
        // The original leave has already posted link-down; MLAN still owns
        // storage. The phase alone can no longer tell us this is a drain.
        f.radio.unavailable=true;
        assert(!s.handle(Cmd::power,&off) && s.phase==Phase::idle && f.timer.wait==50);
        assert(s.handle(Cmd::join,f.join)==kIOReturnBusy && !f.radio.starts);
        assert(s.handle(Cmd::scan,f.request)==kIOReturnBusy);
        if (action==1) assert(!s.handle(Cmd::power,&on));
        if (action==2) assert(!s.handle(Cmd::shutdown,nullptr));
        f.radio.unavailable=false;
        s.step(action==3 ? 6000 : 50);
        assert(!s.offAfterLeave && f.radio.powerSets==unsigned(!action));
    }
    for (bool late:{false,true}) {
        Fixture f;
        auto &s=f.sta;
        assert(!s.handle(Cmd::join,f.join));
        assert(!s.handle(Cmd::power,&off));
        assert(s.phase==Phase::canceling && s.offAfterLeave && f.radio.cancels==1);
        f.radio.join[0]=late ? 11 : 12;
        f.radio.join[3]=late;
        s.step();
        if (late) {
            assert(s.phase==Phase::leaving && f.radio.leaves==1 && !f.radio.powerSets);
            f.radio.join[3]=0;
            s.step();
        }
        assert(!f.radio.visible && f.radio.powerSets==1 && f.radio.power==0);
    }
    printf("Power drains: %u orderings, %u submissions, 4 busy-host and 2 canceled joins.\n",
           cases,completed);
}
#endif

#ifdef ORCHARD_LATE_NOTICE_TEST
static void lateNotice() {
    bool on=true,off=false;
    for (unsigned delay:{50u,499u,500u,2000u}) {
        for (unsigned outcome=0;outcome!=3;++outcome) {
            Fixture f;
            auto &s=f.sta;
            const bool due=delay<500;
            if (outcome==1) s.rejected=AirportWCL::DriverAvailable;
            s.shutdownInNotice=outcome==2;
            for (unsigned i=0;i<32;++i) assert(!s.handle(Cmd::power,&on));
            assert(f.timer.wait==50 && s.events.size()==2);
            s.step(delay);
            assert(s.optionalNotices==unsigned(due) && s.events.size()==2+unsigned(due));
            assert(!s.noticeFailed && !f.radio.powerSets && !f.radio.powerPolls);
            if (!s.stopped) assert(!s.handle(Cmd::power,&on));
            s.step();
            assert(s.optionalNotices==unsigned(due) && s.stopped==(due && outcome==2));
        }
    }
    for (unsigned variant=0;variant<10;++variant) {
        Fixture f;
        auto &s=f.sta;
        if (variant==0) f.timer.fail=true;
        if (variant==1) s.up=true;
        if (variant==2) s.publishing=true;
        if (variant==3) s.noticeFailed=true;
        assert(!s.handle(Cmd::power,&on));
        switch (variant) {
        case 4: assert(!s.handle(Cmd::power,&off)); break;
        case 5: assert(!s.handle(Cmd::scan,f.request)); break;
        case 6: assert(!s.handle(Cmd::join,f.join)); break;
        case 7: assert(!s.handle(Cmd::shutdown,nullptr)); break;
        case 8: f.controller.radioState=-1; break;
        case 9: s.publishing=true; break;
        }
        s.step();
        assert(!s.optionalNotices && f.radio.powerSets==unsigned(variant==4));
    }
    Fixture f;
    f.batch(36);
    assert(!f.sta.handle(Cmd::power,&on));
    f.sta.step();
    assert(!f.sta.optionalNotices && !f.radio.powerSets);
    puts("Late listener: 12 timing/callback cases and 11 cancellation or in-use paths passed.");
}
#endif

#ifdef ORCHARD_PEER_START
static void peerPower() {
    bool off=false,on=true;
    for (int reply:{0,1,-2}) {
        Fixture f;
        auto &s=f.sta;
        assert(!f.controller.primes && !s.handle(Cmd::power,&off));
        f.radio.reply=0;
        s.step();
        assert(!f.controller.primes && !f.controller.radioState);
        assert(!s.handle(Cmd::power,&on) && !s.handle(Cmd::power,&on));
        assert(!f.controller.primes && f.controller.radioState==-1);
        f.radio.reply=reply;
        s.step();
        assert(f.controller.primes==unsigned(reply==1) && f.radio.powerSets==2);
    }
    {
        Fixture f;
        assert(!f.sta.handle(Cmd::power,&on));
        assert(f.controller.primes==1 && !f.radio.powerSets);
    }
    {
        Fixture f;
        assert(!f.sta.handle(Cmd::scan,f.request));
        assert(f.controller.primes==1 && !f.radio.powerSets);
    }
    puts("Peer power: initial Off/On, repeated On, failed readback and powered scan checked.");
}
#endif

int main() {
#ifdef ORCHARD_LATE_NOTICE_TEST
    lateNotice();
#endif
#ifdef ORCHARD_PEER_START
    peerPower();
#endif
#ifdef ORCHARD_TOGGLE
    powerDrains();
#endif
#ifdef ORCHARD_RECOVERY
    recovery();
    disconnectThenOff();
#endif
#ifdef ORCHARD_SESSION
    partialScans();
#endif
#ifdef ORCHARD_JOIN
    preflight();
    linkUpdates();
#endif
    {
        Fixture f;
        f.sta.window={};
        assert(f.sta.handle(Cmd::join,f.join)==kIOReturnNotReady);
        f.sta.plan.channels[6]=1;
        f.batch(36);
        assert(!f.radio.preserved);
        f.batch(6); // empty new channel, MLAN retains only the earlier result
        assert(f.radio.preserved && !f.sta.finalScan);
        const uint32_t counts[]={1,2,0,1,2,2,1,1,2};
        assert(!memcmp(counts,f.controller.counts,sizeof(counts)));
        assert(!f.sta.handle(Cmd::join,f.join) && f.radio.starts==1 && !f.sta.window.valid);
    }
    for (unsigned issue=0;issue<7;++issue) {
        Fixture f;
        f.sta.plan.channels[6]=1;
        if (issue==0) f.sta.rejected=AirportWCL::ScanResult;
        if (issue==1) f.sta.rejected=AirportWCL::ScanDone;
        if (issue==2) f.radio.valid=false;
        f.batch(36,issue==3 ? MaxSites+1 : 1);
        if (issue<4) assert(!f.sta.window.valid && f.sta.scans.failed==1);
        if (issue==4) nowMS+=60000;
        if (issue==5) assert(!f.sta.handle(Cmd::leave,nullptr));
        if (issue==6) {
            assert(!f.sta.handle(Cmd::scan,f.request));
            assert(!f.sta.handle(Cmd::abort,nullptr));
        }
        assert(f.sta.handle(Cmd::join,f.join)==kIOReturnNotReady && !f.radio.starts);
    }
    {
        Fixture f;
        f.sta.plan.channels[6]=1;
        f.batch(36);
        f.request[0x1c]=4;
        memcpy(f.request+0x20,"else",4);
        f.batch(6);
        assert(!f.radio.preserved && f.sta.scans.posted==1);
        assert(f.sta.handle(Cmd::join,f.join)==kIOReturnUnsupported && !f.radio.starts);
    }
    for (unsigned event:{AirportWCL::ResetInterface,AirportWCL::DriverAvailable}) {
        Fixture f;
        f.sta.published=false;
        f.sta.events.clear();
        f.sta.rejected=event;
        assert(f.sta.handle(Cmd::ready,nullptr)==kIOReturnNotReady);
        assert(!f.sta.published && f.sta.phase==Phase::failed);
        assert(f.sta.handle(Cmd::ready,nullptr)==kIOReturnNotReady);
        assert(f.sta.handle(Cmd::scan,f.request)==kIOReturnNotReady);
    }
    for (bool cancel:{false,true}) {
        Fixture f;
        assert(!f.sta.handle(Cmd::join,f.join));
        if (cancel) assert(!f.sta.handle(Cmd::cancel,nullptr));
        assert(f.radio.cancels==unsigned(cancel));
        f.radio.join[0]=11; f.radio.join[2]=1; f.radio.join[3]=1;
        f.radio.rssi=-48;
        f.sta.step();
        assert(!f.radio.visible && !f.radio.signal && !f.radio.leaves && !f.sta.up);
        f.radio.join[2]=0;
        f.radio.leaveBusy=true;
        f.sta.step();
        if (cancel) {
            assert(f.sta.phase==Phase::canceling && !f.radio.visible && f.radio.leaves==1);
            f.radio.leaveBusy=false;
            f.sta.step();
            assert(f.sta.phase==Phase::leaving && f.radio.leaves==2 && !f.radio.visible);
            f.radio.join[3]=0;
            f.sta.step();
            assert(f.sta.phase==Phase::idle && !f.sta.up);
        } else {
            assert(f.sta.up && f.radio.visible==1);
            f.timer.fail=true;
            assert(f.sta.handle(Cmd::leave,nullptr)==kIOReturnNoResources);
            assert(f.sta.phase==Phase::idle && !f.radio.leaves && f.sta.up);
            f.timer.fail=false;
            assert(f.sta.handle(Cmd::leave,nullptr)==kIOReturnBusy);
            assert(f.sta.phase==Phase::idle && f.radio.leaves==1 && f.sta.up);
        }
    }
    {
        Fixture f;
        f.associate();
        assert(!f.sta.handle(Cmd::cancel,nullptr));
        f.radio.leaveBusy=true;
        f.sta.step(46000);
        assert(f.sta.phase==Phase::failed && f.controller.failed && !f.sta.up && !f.radio.visible);
    }
    {
        Fixture f;
        auto &s=f.sta;
        assert(!s.handle(Cmd::scan,f.request));
        assert(s.handle(Cmd::join,f.join)==kIOReturnBusy);
        s.step();
        f.radio.scan[0]=2;
        f.radio.scan[2]=1;
        s.step();
        assert(s.finalScan<0);
        f.radio.scan[2]=2;
        s.step();
        assert(!s.finalScan && s.events[2]==AirportWCL::ScanResult);
        f.associate();
        f.radio.rssi=-54;
        s.step();
        assert(s.up && !s.finalJoin && f.radio.visible==1 && f.timer.wait==1000);
        const std::vector<unsigned> expected={AirportWCL::ResetInterface,AirportWCL::DriverAvailable,AirportWCL::ScanResult,
                  AirportWCL::ScanDone,AirportWCL::AssocComplete,AirportWCL::LinkStatus,
                  AirportWCL::FirstBeacon,AirportWCL::ConnectComplete,AirportWCL::LqmUpdate};
        assert(s.events==expected);
        apple80211_rssi_data signal{};
        assert(!s.handle(Cmd::rssi,&signal) && signal.rssi[0]==-54);
        Beacon b{};
        assert(!s.handle(Cmd::bss,&b) && b.meta.rssi==-54 && b.meta.channel==36);
        f.radio.join[3]=0;
        s.step();
        assert(!s.up && s.events.back()==AirportWCL::Deauth);
        assert(s.handle(Cmd::bss,&b)==kIOReturnNotReady);
        assert(!s.handle(Cmd::shutdown,nullptr) && !f.timer.wait);
        s.step();
        assert(s.handle(Cmd::scan,f.request)==kIOReturnNotReady);
    }
    {
        Fixture f;
        assert(!f.sta.handle(Cmd::join,f.join));
        assert(!f.sta.handle(Cmd::cancel,nullptr));
        assert(!f.sta.handle(Cmd::leave,nullptr));
        f.sta.step();
        assert(f.sta.phase==Phase::canceling);
        f.radio.join[0]=11; f.radio.join[3]=1;
        f.sta.step();
        assert(f.sta.phase==Phase::leaving && !f.sta.up && f.radio.leaves==1);
        f.radio.join[3]=0;
        f.sta.step();
        assert(f.sta.phase==Phase::idle && !f.radio.visible && f.sta.finalJoin<0);
    }
    {
        Fixture f;
        f.associate();
        f.sta.step(41000);
        assert(f.sta.finalJoin==kIOReturnTimeout && !f.sta.up);
        f.sta.step();
        assert(f.radio.leaves==1);
        f.sta.step(6100);
        assert(f.controller.failed && !f.radio.visible && !f.sta.up);
    }
    {
        Fixture f;
        f.radio.count=2;
        assert(f.sta.handle(Cmd::join,f.join)==kIOReturnUnsupported && !f.radio.starts);
        f.radio.count=1;
        f.join[0x21c]=4;
        assert(f.sta.handle(Cmd::join,f.join)==kIOReturnNotFound && !f.radio.starts);
        f.join[0x21c]=2;
        f.radio.valid=false;
        assert(f.sta.handle(Cmd::join,f.join)==kIOReturnNotReady);
        f.radio.valid=true;
        assert(!f.sta.handle(Cmd::join,f.join));
        f.radio.join[0]=12;
        f.sta.step();
        assert(f.sta.finalJoin==kIOReturnError && !f.radio.visible);
        f.sta.step();
        assert(f.sta.phase==Phase::idle);
    }
    {
        Fixture f;
        f.timer.fail=true;
        assert(f.sta.handle(Cmd::join,f.join)==kIOReturnNoResources && !f.radio.starts);
        f.timer.fail=false;
        f.radio.unavailable=true;
        assert(f.sta.handle(Cmd::scan,f.request)==kIOReturnBusy);
        f.radio.unavailable=false;
        assert(!f.sta.handle(Cmd::scan,f.request));
        f.sta.step(21000);
        assert(f.sta.finalScan==kIOReturnTimeout);
        assert(!f.sta.handle(Cmd::scan,f.request));
        assert(!f.sta.handle(Cmd::abort,nullptr) && f.sta.finalScan==kIOReturnAborted);
    }
    {
        Fixture f;
        f.associate();
        f.radio.rssi=-72;
        f.sta.step();
        bool on=true,off=false;
        assert(!f.sta.handle(Cmd::power,&off) && f.radio.leaves==1 && f.radio.power<0);
#ifdef ORCHARD_TOGGLE
        assert(!f.sta.handle(Cmd::power,&on) && !f.sta.offAfterLeave);
        assert(!f.sta.handle(Cmd::power,&off) && f.radio.leaves==1 && f.sta.offAfterLeave);
#else
        assert(f.sta.handle(Cmd::power,&on)==kIOReturnBusy);
#endif
        f.radio.join[3]=0;
        f.radio.unavailable=true;
        f.sta.step();
        assert(!f.sta.up && f.sta.offAfterLeave && f.radio.power<0);
        f.radio.unavailable=false;
        f.sta.step();
        assert(f.radio.power==0 && f.controller.radioState==-1);
        f.radio.reply=0;
        f.sta.step();
        assert(!f.controller.radioState && f.sta.handle(Cmd::scan,f.request)==kIOReturnOffline);
        f.radio.reply=-1;
        assert(!f.sta.handle(Cmd::power,&on) && f.radio.power==1);
        f.sta.step();
        assert(f.controller.radioState==-1);
        f.radio.reply=1;
        f.sta.step();
        assert(f.controller.radioState==1 && f.sta.phase==Phase::idle);
        f.radio.reply=-1;
        assert(!f.sta.handle(Cmd::power,&off));
        f.sta.step(5000);
        assert(f.controller.radioState==-1 && f.controller.failed);
    }
    for (bool on:{false,true}) {
        for (unsigned issue=0;issue<8;++issue) {
            Fixture f;
            f.controller.radioState=!on;
            const int expected=on ? 1 : 0;
            f.timer.fail=issue==0;
            bool target=on,opposite=!on;
            auto rc=f.sta.handle(Cmd::power,&target);
            if (!issue) {
                assert(rc==kIOReturnNoResources && f.controller.radioState==!on && f.radio.power<0);
                continue;
            }
            assert(!rc && f.controller.radioState==-1 && f.radio.power==expected);
            assert(f.sta.handle(Cmd::power,&opposite)==kIOReturnBusy);
            assert(!f.sta.handle(Cmd::power,&target));
            f.radio.reply=issue==1 ? !on : issue==2 ? 2 : issue==3 ? -2 : issue==4 ? -1 : expected;
            f.timer.fail=issue==4;
            if (issue==5) f.radio.powerDelay=1;
            f.sta.step(issue==6 ? 4000 : 3999);
            assert(f.radio.powerPolls==(issue==6 ? 0 : 1));
            if (issue==7) {
                assert(f.sta.phase==Phase::idle && f.controller.radioState==expected);
            } else {
                assert(f.sta.phase==Phase::failed && f.controller.radioState==-1 && f.controller.failed);
                assert(f.sta.handle(Cmd::power,&target)==kIOReturnNotReady);
            }
        }
    }
    puts("Native station: scan, association, signal, disconnect, late cancellation, power and timeouts passed.");
}
