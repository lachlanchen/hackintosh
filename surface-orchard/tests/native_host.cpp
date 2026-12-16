// SPDX-License-Identifier: GPL-2.0-only
// Use the unmodified native-trial translation unit. Link only its host-side
// request and completion handlers, never an IOKit or hardware implementation.
#include <IOKit/IOLocks.h>
#include <IOKit/IOLib.h>
#include <kern/thread_call.h>
#include <kern/clock.h>
#include <libkern/libkern.h>

extern "C" int puts(const char *);
extern "C" void exit(int) __attribute__((noreturn));
#define checkHost(cond) do { if (!(cond)) { puts("Failed: " #cond); exit(1); } } while (0)

struct alignas(16) Lock { bool held; };
struct alignas(16) Call { bool queued; uint64_t deadline; };
static void lockState(IOLock *opaque,bool take) {
    auto lock=reinterpret_cast<Lock *>(opaque);
    checkHost(lock && lock->held!=take);
    lock->held=take;
}
static bool queueTestCall(thread_call_t opaque,uint64_t deadline=0) {
    auto call=reinterpret_cast<Call *>(opaque);
    checkHost(call);
    const bool previous=call->queued;
    *call={true,deadline};
    return previous;
}
#undef IOLockLock
#undef IOLockUnlock
#define IOLockLock(l) lockState(l,true)
#define IOLockUnlock(l) lockState(l,false)
#define thread_call_enter(c) queueTestCall(c)
#define thread_call_enter_delayed(c,t) queueTestCall(c,t)
#define thread_call_cancel(c) checkHost(false)
#define clock_interval_to_deadline(ms,scale,p) (*(p)=ms)
#define IOLog(...) ((void)0)
#if __has_include("StationClock.h")
static uint64_t simulatedTime;
#define absolutetime_to_nanoseconds(t,out) ((void)(t),*(out)=++simulatedTime)
#endif
#include "MarvellW8897MlanHost.cpp"

namespace Host=MarvellW8897MlanHost;
static Host::Context host;
static pmlan_ioctl_req submitted;
static bool cachedSet, syncRead;
static Call mainJob,readJob,connectJob,timeoutJob,networkJob;
static Lock scanLock,connectLock;
static constexpr uint8_t ssid[]={'S','B','2'};
static constexpr uint8_t bssid[]={2,0,0,0,0,42};
static const uint8_t pmk[32]={0x76,0,0x1d,0,0x52,0,0xed};
static constexpr uint8_t rsn[]={48,20,1,0,0,15,172,4,1,0,0,15,172,4,1,0,0,15,172,2,0,0};

extern "C" void *scanReset(unsigned,unsigned);
extern "C" void scanStore(unsigned,unsigned,int,int,const uint8_t *,const uint8_t *,unsigned);
extern "C" void scanRead(mlan_ioctl_req *);

extern "C" mlan_status mlan_ioctl(t_void *adapter,pmlan_ioctl_req request) {
    checkHost(adapter==host.adapter && adapter && !submitted && request && !request->bss_index);
    checkHost(!scanLock.held && !connectLock.held);
    if (cachedSet && request->req_id==MLAN_IOCTL_RADIO_CFG && request->action==MLAN_ACT_SET)
        return MLAN_STATUS_SUCCESS;
    if (syncRead && request==&host.scanReadRequest) {
        scanRead(request);
        return MLAN_STATUS_SUCCESS;
    }
    submitted=request;
    return MLAN_STATUS_PENDING;
}

static void reset() {
    checkHost(!submitted && !scanLock.held && !connectLock.held);
    bzero(&host,sizeof(host));
    syncRead=false;
    mainJob=readJob=connectJob=timeoutJob=networkJob={};
    host.adapter=scanReset(sizeof(BSSDescriptor_t),sizeof(mlan_scan_resp));
    host.initComplete=1;
    host.mainCall=reinterpret_cast<thread_call_t>(&mainJob);
    host.scanReadCall=reinterpret_cast<thread_call_t>(&readJob);
    host.connectCall=reinterpret_cast<thread_call_t>(&connectJob);
    host.networkCall=reinterpret_cast<thread_call_t>(&networkJob);
    host.connectTimeoutCall=reinterpret_cast<thread_call_t>(&timeoutJob);
    host.scanLock=reinterpret_cast<IOLock *>(&scanLock);
    host.connectLock=reinterpret_cast<IOLock *>(&connectLock);
}

static void finish(mlan_ioctl_req &req,mlan_status status=MLAN_STATUS_SUCCESS) {
    checkHost(submitted==&req && mainJob.queued);
    mainJob.queued=false;
    submitted=nullptr;
    checkHost(Host::completionIoctl(&host,&req,status)==MLAN_STATUS_SUCCESS);
    checkHost(!scanLock.held && !connectLock.held);
}

static void event(mlan_event_id id,bool same=true) {
    alignas(mlan_event) uint8_t data[sizeof(mlan_event)+6]{};
    auto ev=reinterpret_cast<mlan_event *>(data);
    ev->event_id=id;
    if (id==MLAN_EVENT_ID_DRV_CONNECTED) {
        ev->event_len=6;
        memcpy(ev->event_buf,bssid,6);
        if (!same) ++ev->event_buf[5];
    }
    checkHost(Host::completionEvent(&host,ev)==MLAN_STATUS_SUCCESS);
}

static void finishScan() {
    finish(host.scanRequest);
    checkHost(readJob.queued && !submitted);
    readJob.queued=false;
    Host::scanReadCallFired(&host,nullptr);
    if (syncRead) {
        checkHost(!submitted && !mainJob.queued && host.scanResultPhase==2 && connectJob.queued);
        return;
    }
    checkHost(submitted==&host.scanReadRequest && submitted->action==MLAN_ACT_GET);
    scanRead(submitted);
    finish(host.scanReadRequest);
}

#include "native_wcl.inc"

static void completeScan(bool secure, ScanWire::OrchardInfra *sta=nullptr) {
    uint8_t body[64]={0,0,0,0,0,0,0,0,100,0,1,0,0,sizeof(ssid),'S','B','2',3,1,36};
    unsigned n=20;
    if (secure) {
        body[10]|=0x10;
        memcpy(body+n,rsn,sizeof(rsn));
        n+=sizeof(rsn);
    }
    checkHost(scanReset(sizeof(BSSDescriptor_t),sizeof(mlan_scan_resp))==host.adapter);
    scanStore(0,36,-52,secure,bssid,body,n);
    if (sta) sta->expect(-52,36,bssid,body,n);
    finishScan();
    orchard::wifi::Beacon saved{};
    unsigned count=0;
    checkHost(Host::copyBeacon(&host,0,saved,count) && count==1 && saved.meta.rssi==-52);
    checkHost(saved.security()==(secure ? orchard::wifi::Security::wpa2 : orchard::wifi::Security::open));
}

// Reproduce the observed 7 / 6 / empty batch shape, using only generated
// records. WCL receives each BSS once, but the prior two channels stay
// available to the user's later selection until the next sweep.
static void batches(unsigned formats) {
    using namespace orchard::wifi;
    reset();
    syncRead=(formats&4)!=0;
    ScanWire::OrchardInfra sta;
    auto &window=sta.window;
    const uint8_t channel[]={6,36,149,6};
    const unsigned arrivals[]={7,6,0,0}, retained[]={7,13,13,0};
    unsigned posted=0,parsed=0;
    for (unsigned pass=0;pass<4;++pass) {
        const unsigned ch=channel[pass];
        sta.plan.channels[ch]=1;
        sta.expected=sta.seen=0;
        uint8_t raw[0x1550]{};
        raw[0x40]=1; raw[0x54]=1; raw[0x5c]=uint8_t(ch); raw[0x60]=ch>14?0x10:8;
        ScanWire::now=200+2500*pass;
        checkHost(sta.handle(ScanWire::OrchardInfra::Request::scan,raw)==kIOReturnSuccess);
        checkHost(!window.valid && sta.source.armed && submitted==&host.scanRequest);
        const auto &filter=sta.filter;
        auto req=reinterpret_cast<const mlan_ds_scan *>(submitted->pbuf);
        auto cfg=reinterpret_cast<const wlan_user_scan_cfg *>(req->param.user_scan.scan_cfg_buf);
        checkHost(cfg->chan_list[0].chan_number==ch && !cfg->chan_list[1].chan_number);
        checkHost(cfg->keep_previous_scan==(pass==1 || pass==2));
        if (!cfg->keep_previous_scan)
            checkHost(scanReset(sizeof(BSSDescriptor_t),sizeof(mlan_scan_resp))==host.adapter);
        const unsigned start=retained[pass]-arrivals[pass];
        for (unsigned i=start;i<retained[pass];++i) {
            const bool extended=(formats>>pass)&1, secure=i%2;
            uint8_t id[]={2,1,2,3,4,uint8_t(i+1)};
            uint8_t body[80]={0,0,0,0,0,0,0,0,100,0,1,0,0,4,'l','a','b',uint8_t('A'+i),
                              1,2,0x8c,0x12,3,1,uint8_t(ch)};
            unsigned n=extended && ch>14 ? 22 : 25;
            if (secure) {
                body[10]=0x11;
                memcpy(body+n,rsn,sizeof(rsn));
                n+=sizeof(rsn);
            }
            scanStore(i,ch,-34-int(i),extended,id,body,n);
            sta.expect(-34-int(i),ch,id,body,n);
            bzero(body,sizeof(body));
        }
        sta.source.armed=false;
        sta.tick(&sta,sta.timer);
        checkHost(sta.source.armed && !sta.seen && sta.done==pass);
        finishScan();
        sta.source.armed=false;
        ScanWire::now+=1200;
        sta.tick(&sta,sta.timer);
        checkHost(!sta.source.armed && sta.seen==arrivals[pass] && sta.done==pass+1);
        unsigned long long status[4]{};
        checkHost(Host::getScanStatus(&host,status) && status[0]==2 && !status[1] && status[2]==2);
        checkHost(status[3]==retained[pass] && host.sitesValid && host.siteCount==retained[pass]);
        unsigned matched=0,count=0;
        Beacon b{};
        for (unsigned i=0;i<retained[pass];++i) {
            checkHost(Host::copyBeacon(&host,i,b,count) && count==retained[pass]);
            checkHost(b.meta.bssid[5]==i+1 && b.meta.ssidLength==4 && b.meta.ssid[3]=='A'+i);
            checkHost(b.meta.rssi==-34-int(i) && b.meta.channel==(i<7?6:36));
            checkHost(b.security()==(i%2 ? Security::wpa2 : Security::open));
            checkHost(b.matches(window.visible) && b.matches(filter)==(i>=start));
            checkHost(AirportWCL::validIEs(b.elements,b.meta.ieLength));
            if (b.matches(filter)) ++matched;
            AirportWCL::JoinRequest j{};
            j.ssidLength=4; j.lowerAuth=1; j.channelSpec=b.meta.channelSpec;
            memcpy(j.ssid,b.meta.ssid,4);
            memcpy(j.bssid,b.meta.bssid,6);
            if (i%2) { j.upperAuth=8; j.keyLength=32; j.keyCipher=6; }
            checkHost(b.selected(j));
        }
        checkHost(matched==arrivals[pass]);
        posted+=matched;
        parsed+=retained[pass];
        const uint32_t totals[]={1,pass+1,0,pass>2?2:pass,parsed,parsed,posted,posted,pass+1};
        checkHost(!memcmp(sta.controller.counts,totals,sizeof(totals)));
        checkHost(window.joinable(ScanWire::now));
    }
    checkHost(posted==13);
}

// Keep the valid infrastructure beacons on both sides of unusable rows.
// The two-byte IE length matters for modern APs with longer descriptors.
static void mixedTable(bool extended,bool immediate,bool filterByChannel) {
    reset();
    syncRead=immediate;
    ScanWire::OrchardInfra sta;
    sta.plan.channels[6]=sta.plan.channels[36]=1;
    uint8_t raw[0x1550]{};
    raw[0x40]=1;
    if (filterByChannel) {
        raw[0x54]=1;
        raw[0x5c]=36;
        raw[0x60]=0x10;
    }
    ScanWire::now=1000;
    checkHost(sta.handle(ScanWire::OrchardInfra::Request::scan,raw)==kIOReturnSuccess);
    for (unsigned i=0;i<6;++i) {
        const uint8_t ch=i<3?6:36;
        uint8_t id[]={2,1,2,3,4,uint8_t(i+1)};
        uint8_t body[400]={0,0,0,0,0,0,0,0,100,0,1,0,0};
        const unsigned len=i==0?0:4; // suppressed name
        body[13]=uint8_t(len);
        unsigned n=14;
        if (len) {
            memcpy(body+n,"lab",3);
            body[n+3]=uint8_t('A'+i);
            n+=len;
        }
        body[n++]=3; body[n++]=1; body[n++]=ch;
        if (i==2) body[10]=2;  // IBSS
        if (i==4) body[8]=0;   // invalid beacon interval
        if (i==5) {
            body[10]=0x11;
            memcpy(body+n,rsn,sizeof(rsn));
            n+=sizeof(rsn);
            body[n++]=221;
            body[n++]=240;
            body[n]=2;
            n+=240;
            checkHost(n-12>255);
        }
        scanStore(i,ch,-42-int(i),extended,id,body,n);
        if ((i==1 && !filterByChannel) || i==3 || i==5)
            sta.expect(-42-int(i),ch,id,body,n);
    }
    finishScan();
    sta.source.armed=false;
    ScanWire::now+=500;
    sta.tick(&sta,sta.timer);
    const unsigned matched=filterByChannel?2:3;
    const uint32_t totals[]={1,1,0,0,6,3,matched,matched,1};
    checkHost(host.siteCount==3 && sta.seen==matched && sta.done==1);
    checkHost(!memcmp(sta.controller.counts,totals,sizeof(totals)));
    checkHost(host.sites[2].security()==orchard::wifi::Security::wpa2);
    checkHost(sta.window.joinable(ScanWire::now));
}

static void scan() {
    orchard::wifi::Sweep sweep{};
    sweep.types[6]=1;
    sweep.types[36]=2;
    sweep.preserve=true;
    // A cancelled association's successful directed lookup is not discovery.
#ifdef ORCHARD_RECOVERY
    checkHost(host.sitesValid && host.scanConfirmation && host.scanRequest.pbuf==host.scanParams);
#else
    checkHost(host.sitesValid && host.scanData.sub_command==MLAN_OID_SCAN_SPECIFIC_SSID);
#endif
    checkHost(Host::requestScan(&host,nullptr,0,&sweep)==3 && !submitted);
    sweep.preserve=false;
    checkHost(!Host::requestScan(&host,nullptr,0,&sweep));
    checkHost(Host::requestScan(&host,nullptr,0,&sweep)==1);
    checkHost(submitted==&host.scanRequest && submitted->action==MLAN_ACT_SET);
    auto req=reinterpret_cast<const mlan_ds_scan *>(submitted->pbuf);
    checkHost(req->sub_command==MLAN_OID_SCAN_USER_CONFIG);
    auto cfg=reinterpret_cast<const wlan_user_scan_cfg *>(req->param.user_scan.scan_cfg_buf);
    checkHost(cfg->chan_list[0].chan_number==6 && cfg->chan_list[0].scan_type==1);
    checkHost(cfg->chan_list[1].chan_number==36 && cfg->chan_list[1].scan_type==2);
    checkHost(!cfg->chan_list[2].chan_number);
    checkHost(!cfg->keep_previous_scan);
    completeScan(false);
    sweep={};
    sweep.preserve=true;
    sweep.types[11]=1;
    checkHost(Host::requestScan(&host,ssid,sizeof(ssid),&sweep)==3 && !submitted);
    checkHost(!Host::requestScan(&host,nullptr,0,&sweep));
    checkHost(cfg->keep_previous_scan==MTRUE && cfg->chan_list[0].chan_number==11);
    completeScan(false);
}

static void pump() {
    checkHost(connectJob.queued && !submitted);
    connectJob.queued=false;
    Host::connectCallFired(&host,nullptr);
}

static unsigned selectPeer(bool secure) {
    const auto key=secure ? pmk : nullptr;
    const unsigned length=secure ? sizeof(pmk) : 0;
#ifdef ORCHARD_CONFIRM
    return Host::requestConnect(&host,ssid,sizeof(ssid),key,length,bssid,36);
#else
    return Host::requestConnect(&host,ssid,sizeof(ssid),key,length,bssid);
#endif
}

static void advanceConnect(bool secure,unsigned failPhase,bool changed,unsigned cancelAt) {
#ifdef ORCHARD_RECOVERY
    checkHost(host.scanConfirmation && host.scanRequest.pbuf==host.scanParams);
    auto scanData=reinterpret_cast<const mlan_ds_scan *>(host.scanRequest.pbuf);
    auto cfg=reinterpret_cast<const wlan_user_scan_cfg *>(scanData->param.user_scan.scan_cfg_buf);
    checkHost(scanData->sub_command==MLAN_OID_SCAN_USER_CONFIG && !cfg->keep_previous_scan);
    checkHost(!memcmp(cfg->specific_bssid,bssid,6) && !cfg->ssid_list[0].ssid[0]);
    checkHost(cfg->chan_list[0].chan_number==36 && cfg->chan_list[0].scan_type==2 &&
              cfg->chan_list[0].scan_time==230 && !cfg->chan_list[1].chan_number);
#else
    checkHost(host.scanData.sub_command==MLAN_OID_SCAN_SPECIFIC_SSID);
#endif
    if (cancelAt==1) {
        Host::cancelBeforeAssociation(&host);
        checkHost(Host::requestPower(&host,false)==1);
    }
    completeScan(secure!=changed);
    const uint8_t zero[sizeof(pmk)]{};
    if (changed || cancelAt==1) {
        pump();
        checkHost(!submitted && host.connectPhase==12 && !host.associated);
        checkHost(!memcmp(zero,host.connectPassphrase,sizeof(zero)));
        return;
    }
    for (unsigned phase=2;phase<=9;++phase) {
        if (!secure && (phase==5 || phase==7)) continue;
        pump();
        checkHost(submitted==&host.connectRequest && host.connectRequestPhase==phase);
        auto &sec=host.connectSecurity;
        auto &ie=host.connectMisc.param.gen_ie;
        auto &peer=host.connectBss.param.ssid_bssid;
        switch (phase) {
        case 2:
            checkHost(host.connectMisc.sub_command==MLAN_OID_MISC_GEN_IE && !ie.len);
            break;
        case 3:
            checkHost(sec.sub_command==MLAN_OID_SEC_CFG_AUTH_MODE && sec.param.auth_mode==MLAN_AUTH_MODE_OPEN);
            break;
        case 4:
            checkHost(sec.sub_command==MLAN_OID_SEC_CFG_ENCRYPT_MODE);
            checkHost(sec.param.encrypt_mode==(secure ? MLAN_ENCRYPTION_MODE_CCMP : MLAN_ENCRYPTION_MODE_NONE));
            break;
        case 5:
            checkHost(secure && sec.sub_command==MLAN_OID_SEC_CFG_PASSPHRASE);
            checkHost(sec.param.passphrase.psk_type==MLAN_PSK_PMK);
            checkHost(!memcmp(sec.param.passphrase.psk.pmk.pmk,pmk,sizeof(pmk)));
            break;
        case 6:
            checkHost(sec.sub_command==MLAN_OID_SEC_CFG_EWPA_ENABLED && sec.param.ewpa_enabled==secure);
            break;
        case 7:
            checkHost(secure && ie.len==sizeof(rsn) && !memcmp(ie.ie_data,rsn,sizeof(rsn)));
            break;
        case 8:
        case 9:
            checkHost(!memcmp(peer.bssid,bssid,6));
            checkHost(peer.ssid.ssid_len==sizeof(ssid) && !memcmp(peer.ssid.ssid,ssid,sizeof(ssid)));
            checkHost(host.connectBss.sub_command==(phase==8 ? MLAN_OID_BSS_FIND_BSS : MLAN_OID_BSS_START));
            if (phase==8) { peer.channel=36; peer.idx=1; peer.bss_band=BAND_A; }
            else checkHost(peer.channel==36);
            break;
        }
        if (phase==cancelAt) {
            Host::cancelBeforeAssociation(&host);
            checkHost(host.connectPending && host.connectPhase==12 && !host.published);
            checkHost(!memcmp(host.connectPassphrase,zero,sizeof(zero)));
            checkHost(selectPeer(false)==1);
            checkHost(Host::requestPower(&host,false)==1);
            if (phase==5) checkHost(!memcmp(sec.param.passphrase.psk.pmk.pmk,pmk,sizeof(pmk)));
            finish(host.connectRequest);
            checkHost(!host.connectPending && host.connectPhase==12 && !connectJob.queued);
            checkHost(!memcmp(sec.param.passphrase.psk.pmk.pmk,zero,sizeof(zero)));
            return;
        }
        if (phase==9 && !failPhase) return;
        finish(host.connectRequest,phase==failPhase ? MLAN_STATUS_FAILURE : MLAN_STATUS_SUCCESS);
        if (phase==8 && cancelAt==9) {
            checkHost(host.connectPhase==9 && !host.connectPending);
            Host::cancelBeforeAssociation(&host);
            pump();
            checkHost(host.connectPhase==12 && !submitted && !host.associated);
            return;
        }
        if (phase>=5 || phase==failPhase) {
            checkHost(!memcmp(host.connectPassphrase,zero,sizeof(zero)));
            checkHost(!memcmp(sec.param.passphrase.psk.pmk.pmk,zero,sizeof(zero)));
        }
        if (phase==failPhase) {
            checkHost(!submitted && !connectJob.queued && !host.published && host.connectPhase==12);
            return;
        }
    }
    checkHost(false);
}

static void join(bool secure,unsigned failPhase=0,bool changed=false,unsigned cancelAt=0) {
    checkHost(!selectPeer(secure));
    advanceConnect(secure,failPhase,changed,cancelAt);
}

static void connected(bool secure,bool eventFirst) {
    if (eventFirst) event(MLAN_EVENT_ID_DRV_CONNECTED);
    finish(host.connectRequest);
    if (!eventFirst) {
        checkHost(host.connectPhase==10 && timeoutJob.queued && timeoutJob.deadline==30000);
        event(MLAN_EVENT_ID_DRV_CONNECTED);
    }
    checkHost(host.connectPhase==11 && host.associated && !host.published);
    if (secure) {
        checkHost(!host.authorized && !Host::beaconSignal(&host,true) && !submitted);
        checkHost(!Host::publishLink(&host,bssid));
        event(MLAN_EVENT_ID_FW_PORT_RELEASE);
    }
    checkHost(host.authorized && !host.published);
}

static void disconnect() {
    checkHost(!Host::disconnect(&host) && submitted==&host.leaveRequest);
    event(MLAN_EVENT_ID_FW_DISCONNECTED);
    checkHost(!host.associated && !host.published && !host.authorized && host.leavePending);
    checkHost(Host::requestPower(&host,false)==1);
    finish(host.leaveRequest);
    checkHost(!host.leavePending);
}

// Select the network from the first batch after a disjoint empty one.
// The second scan inside requestConnect must still confirm this exact BSS.
static void menuJoin(unsigned form,bool early,bool immediate) {
    const bool secure=form!=0;
    reset();
    syncRead=immediate;
    ScanWire::now=100;
    ScanWire::OrchardInfra sta;
    using Request=ScanWire::OrchardInfra::Request;
    uint8_t raw[0x1550]{};
    raw[0x40]=1; raw[0x54]=1; raw[0x5c]=36; raw[0x60]=16;
    sta.plan.channels[36]=sta.plan.channels[149]=1;
    checkHost(!sta.handle(Request::scan,raw));
    completeScan(secure,&sta);
    ScanWire::now+=1200;
    sta.tick(&sta,sta.timer);
    checkHost(sta.done==1 && sta.seen==1);
    sta.expected=sta.seen=0;
    raw[0x5c]=149;
    checkHost(!sta.handle(Request::scan,raw));
    finishScan();
    ScanWire::now+=1200;
    sta.tick(&sta,sta.timer);
    checkHost(sta.done==2 && !sta.seen && sta.continuingScan && host.siteCount==1);
    // 24G720 sends 988 bytes. Only the first 536 + 10 * 18 are needed.
    // Use opaque nonzero data after that prefix, not an implicit zero terminator.
    uint8_t selection[988]{};
    memset(selection+716,0xa5,sizeof(selection)-716);
    selection[4]=120;
    selection[16]=1; selection[28]=sizeof(ssid); selection[532]=1;
    memcpy(selection+0x20,ssid,sizeof(ssid));
    memcpy(selection+540,bssid,6);
    selection[552]=36; selection[553]=0xd0;
    if (secure) {
        // Exercise both PMK tags with and without a supplied RSN override.
        selection[20]=8; selection[68]=sizeof(pmk); selection[72]=form<=2 ? 6 : 7;
        memcpy(selection+0x50,pmk,sizeof(pmk));
        selection[212]=(form&1) ? sizeof(rsn) : 0;
        memcpy(selection+214,rsn,sizeof(rsn));
    }
    ScanWire::now+=20000;
    auto reject=[&](unsigned offset,uint8_t value,IOReturn expected) {
        const auto original=selection[offset];
        selection[offset]=value;
        checkHost(sta.handle(Request::join,selection)==expected);
        checkHost(!submitted && !host.connectPending && !host.authorized && !host.published);
        checkHost(sta.window.valid && !sta.connected && !sta.up);
        selection[offset]=original;
    };
    reject(532,0,kIOReturnBadArgument);
    reject(532,11,kIOReturnBadArgument);
    reject(540,3,kIOReturnBadArgument);
    reject(552,149,kIOReturnUnsupported);
    reject(553,0x10,kIOReturnUnsupported);
    reject(32,0,kIOReturnUnsupported);
    reject(20,4,kIOReturnUnsupported);
    // An unknown first choice must not silently join the second one.
    selection[532]=2;
    memcpy(selection+554,selection+536,18);
    reject(545,0x3e,kIOReturnNotFound);
    selection[532]=1;
    checkHost(!sta.handle(Request::join,selection) && !sta.window.valid && !sta.connected);
    bzero(selection,sizeof(selection));
    advanceConnect(secure,0,false,0);
    connected(secure,early);
    sta.tick(&sta,sta.timer);
    checkHost(!sta.up && !sta.connected && submitted==&host.signalRequest);
    host.signalData.param.signal.bcn_rssi_last=-47;
    finish(host.signalRequest);
    ScanWire::now+=50;
    sta.tick(&sta,sta.timer);
    checkHost(sta.up && sta.connected==5 && host.published && !sta.handle(Request::linked,nullptr));
    orchard::wifi::Beacon current{};
    checkHost(!sta.handle(Request::bss,&current) && current.meta.rssi==-47);
    checkHost(!memcmp(current.meta.bssid,bssid,6) && current.meta.channel==36);
    checkHost(!sta.handle(Request::shutdown,nullptr));
    disconnect();
}

static void eventBeforeReturn(bool secure,bool same,bool drop,bool success) {
    join(secure);
    Host::cancelBeforeAssociation(&host);
    checkHost(host.connectPhase==9 && host.connectPending);
    event(MLAN_EVENT_ID_DRV_CONNECTED,same);
    if (secure) event(MLAN_EVENT_ID_FW_PORT_RELEASE);
    checkHost(host.associated && host.connectPending && !host.published);
    checkHost(!Host::publishLink(&host,bssid));
    checkHost(!Host::beaconSignal(&host,true));
    if (drop) {
        event(MLAN_EVENT_ID_FW_DISCONNECTED);
        checkHost(!host.associated && host.connectPending);
        checkHost(selectPeer(false)==1);
        checkHost(Host::requestPower(&host,false)==1);
    }
    checkHost(submitted==&host.connectRequest && host.connectRequestPhase==9);
    finish(host.connectRequest,success ? MLAN_STATUS_SUCCESS : MLAN_STATUS_FAILURE);
    checkHost(!host.connectPending && !host.published);
    const bool ok=same && success && !drop;
    checkHost(host.connectPhase==(ok ? 11u : 12u));
    checkHost(Host::publishLink(&host,bssid)==ok);
    if (!drop) disconnect();
}

static void staleSignal() {
    join(true);
    connected(true,true);
    checkHost(!Host::beaconSignal(&host,true) && submitted==&host.signalRequest);
    // Firmware consumed the request; hold its completion across a link change.
    const auto old=submitted;
    const unsigned previous=host.signalGeneration;
    submitted=nullptr;
    mainJob.queued=false;
    event(MLAN_EVENT_ID_FW_DISCONNECTED);
    join(false);
    connected(false,true);
    checkHost(host.linkGeneration!=previous && !Host::beaconSignal(&host,true) && !submitted);
    host.signalData.param.signal.bcn_rssi_last=-53;
    checkHost(Host::completionIoctl(&host,old,MLAN_STATUS_SUCCESS)==MLAN_STATUS_SUCCESS);
    checkHost(!Host::beaconSignal(&host,false) && !host.published);
    checkHost(!Host::beaconSignal(&host,true) && submitted==&host.signalRequest);
    host.signalData.param.signal.bcn_rssi_last=-41;
    finish(host.signalRequest);
    checkHost(Host::beaconSignal(&host,false)==-41 && Host::publishLink(&host,bssid));
    disconnect();
}

static void power() {
    for (unsigned mask=0;mask<4;++mask) {
        const unsigned on=mask&1;
        cachedSet=mask&2;
        for (unsigned fault=0;fault<=12;++fault) {
            auto &r=host.power;
            checkHost(!Host::requestPower(&host,on));
            checkHost(Host::requestPower(&host,!on)==1);
            checkHost(r.setData.sub_command==MLAN_OID_RADIO_CTRL && r.setData.param.radio_on_off==on);
            if (cachedSet) checkHost(!submitted);
            else {
                checkHost(submitted==&r.setRequest && submitted->action==MLAN_ACT_SET);
                checkHost(Host::powerResult(&host)==-1);
                // A response of the other type cannot complete this request.
                checkHost(r.complete(&r.readRequest,MLAN_STATUS_SUCCESS));
                checkHost(Host::powerResult(&host)==-1);
                r.setRequest.data_read_written=sizeof(r.setData);
                finish(r.setRequest);
            }
            checkHost(Host::powerResult(&host)==-1 && submitted==&r.readRequest);
            checkHost(submitted->action==MLAN_ACT_GET && !submitted->data_read_written);
            checkHost(r.readData.sub_command==MLAN_OID_RADIO_CTRL && !r.readData.param.radio_on_off);
            checkHost(Host::requestPower(&host,!on)==1);
            checkHost(r.complete(&r.setRequest,MLAN_STATUS_FAILURE));
            checkHost(Host::powerResult(&host)==-1);
            r.readRequest.data_read_written=sizeof(r.readData);
            r.readData.param.radio_on_off=on;
            switch (fault) {
            case 1: r.readData.param.radio_on_off=!on; break;
            case 2: r.readData.param.radio_on_off=2; break;
            case 3: r.readRequest.data_read_written=0; break;
            case 4: --r.readRequest.buf_len; break;
            case 5: r.readRequest.req_id=MLAN_IOCTL_BSS; break;
            case 6: r.readRequest.action=MLAN_ACT_SET; break;
            case 7: r.readRequest.pbuf=r.setRequest.pbuf; break;
            case 8: r.readData.sub_command=0; break;
            case 9: r.readRequest.bss_index=1; break;
            case 10: r.readRequest.status_code=1; break;
            case 11: ++r.readRequest.data_read_written; break;
            }
            finish(r.readRequest,fault==12 ? MLAN_STATUS_FAILURE : MLAN_STATUS_SUCCESS);
            checkHost(r.complete(&r.readRequest,MLAN_STATUS_SUCCESS));
            checkHost(Host::powerResult(&host)==(fault ? -2 : int(on)));
            checkHost(r.state()==Host::RadioPower::idle && !submitted);
        }
    }
    cachedSet=false;
    for (unsigned fault=0;fault<3;++fault) {
        auto &r=host.power;
        checkHost(!Host::requestPower(&host,true));
        if (fault==1) r.setData.param.radio_on_off=0;
        if (fault==2) r.setRequest.status_code=1;
        finish(r.setRequest,fault ? MLAN_STATUS_SUCCESS : MLAN_STATUS_FAILURE);
        checkHost(Host::powerResult(&host)==-2 && !submitted);
    }
    puts("Radio power: 4 cached/asynchronous confirmations, 48 invalid GETs and 3 failed SETs.");
}

int main() {
#if __has_include("StationClock.h")
    for (unsigned i=0;i<=7;++i) {
        reset();
        t_u64 out[4]={};
        t_u32 generation=0;
        host.linkGeneration=i==1 ? 0 : 7;
        host.authorized=i!=2;
        host.published=i!=3;
        host.associated=i!=4;
        host.leavePending=i==5;
        host.initComplete=i!=6;
        host.shuttingDown=i==7;
        checkHost(!Host::clockOwner(&host,&generation));
        checkHost(Host::stationTimebase(&host,true,nullptr)==!i);
        checkHost(!submitted && mainJob.queued==!i);
        if (i) continue;
        checkHost(Host::clockOwner(&host,&generation)==&host.timebase && generation==7);
        checkHost(!Host::stationTimebase(&host,true,nullptr));
        checkHost(Host::stationTimebase(&host,false,out) && out[0]==1);
#if __has_include("ReceiptRequest.hpp")
        t_u64 report[5]={};
        checkHost(Host::receiptOwner(&host,&generation)==&host.timebase && generation==7);
        host.timebase.observations=0x8000000000000003ULL;
        checkHost(!Host::receiptOwner(&host,&generation));
        checkHost(Host::stationReceipt(&host,false,report) && report[0]==1 &&
                  report[4]==0x1900000000000003ULL);
#endif
        ++host.linkGeneration;
        checkHost(Host::stationTimebase(&host,false,out) && out[0]==2);
#if __has_include("ReceiptRequest.hpp")
        checkHost(Host::stationReceipt(&host,false,report) && report[0]==2 &&
                  report[4]==0x1900000000000000ULL);
#endif
        checkHost(!Host::stationTimebase(&host,true,nullptr));
        checkHost(!Host::clockCompletion(&host,&host.signalRequest,MLAN_STATUS_SUCCESS));
    }
    reset();
    puts("Station clock: manual arm only, 7 readiness failures and generation change; no direct command.");
#endif
    for (unsigned n=0;n<8;++n) batches(n);
    puts("MLAN scan: decoder to station wire, immediate/deferred GET, 104 byte-checked results and 32 ordered completions.");
    for (unsigned n=0;n<8;++n) mixedTable(n&1,n&2,n&4);
    puts("Mixed scan: 48 rows, 24 parsed, 20 delivered, including 8 long WPA2 beacons.");
    for (unsigned n=0;n<20;++n) menuJoin(n/4,n&1,n&2);
    puts("Station wire: 20 simulated 988-byte open/WPA2 selections, 160 rejected requests, fresh signal and link events.");
    reset();
    for (unsigned mask=0;mask<16;++mask) {
        eventBeforeReturn(mask&1,mask&2,mask&4,mask&8);
        reset();
    }
    for (unsigned phase=1;phase<=9;++phase) {
        join(true,0,false,phase);
        if (phase!=5 && phase!=7) join(false,0,false,phase);
    }
    scan();
    join(true);
    connected(true,true);
    checkHost(!Host::beaconSignal(&host,true) && submitted==&host.signalRequest);
    host.signalData.param.signal.bcn_rssi_last=-56;
    finish(host.signalRequest);
    checkHost(Host::beaconSignal(&host,false)==-56 && Host::publishLink(&host,bssid));
    disconnect();
    join(false);
    connected(false,false);
    disconnect();
    join(true,0,true);
    join(false,0,true);
    for (unsigned phase=2;phase<=9;++phase) {
        join(true,phase);
        if (phase!=5 && phase!=7) join(false,phase);
    }
    staleSignal();
    power();
    join(true);
    finish(host.connectRequest);
    event(MLAN_EVENT_ID_DRV_CONNECTED,false);
    event(MLAN_EVENT_ID_FW_PORT_RELEASE);
    checkHost(host.connectPhase==12 && !Host::publishLink(&host,bssid));
    disconnect();
    join(true);
    finish(host.connectRequest);
    Host::connectTimeoutFired(&host,nullptr);
    checkHost(host.connectPhase==12 && !host.published && !host.associated);
    puts("MLAN host fixture: 16 early events, 16 canceled phases, 14 phase failures, secure/open"
         " handoff, scan, stale signal, changed peer, power and timeout verified. No radio.");
    return 0;
}
