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
#include "MarvellW8897MlanHost.cpp"

namespace Host=MarvellW8897MlanHost;
static Host::Context host;
static pmlan_ioctl_req submitted;
static bool cachedSet;
static Call mainJob,readJob,connectJob,timeoutJob,networkJob;
static Lock scanLock,connectLock;
static BSSDescriptor_t ap;
static uint8_t body[64];
static constexpr uint8_t ssid[]={'S','B','2'};
static constexpr uint8_t bssid[]={2,0,0,0,0,42};
static const uint8_t pmk[32]={0x76,0,0x1d,0,0x52,0,0xed};
static constexpr uint8_t rsn[]={48,20,1,0,0,15,172,4,1,0,0,15,172,4,1,0,0,15,172,2,0,0};

extern "C" int orchard_scan_arena(void *adapter,const void *table,unsigned count,
                                   const uint8_t **base,unsigned *capacity,const uint8_t **end) {
    checkHost(adapter==&host && table==&ap && count==1 && scanLock.held);
    *base=body;
    *capacity=sizeof(body);
    *end=body+ap.beacon_buf_size;
    return 1;
}

extern "C" mlan_status mlan_ioctl(t_void *adapter,pmlan_ioctl_req request) {
    checkHost(adapter==&host && !submitted && request && !request->bss_index);
    checkHost(!scanLock.held && !connectLock.held);
    if (cachedSet && request->req_id==MLAN_IOCTL_RADIO_CFG && request->action==MLAN_ACT_SET)
        return MLAN_STATUS_SUCCESS;
    submitted=request;
    return MLAN_STATUS_PENDING;
}

static void reset() {
    checkHost(!submitted && !scanLock.held && !connectLock.held);
    bzero(&host,sizeof(host));
    mainJob=readJob=connectJob=timeoutJob=networkJob={};
    host.adapter=&host;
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

static void completeScan(bool secure) {
    finish(host.scanRequest);
    checkHost(readJob.queued && !submitted);
    readJob.queued=false;
    Host::scanReadCallFired(&host,nullptr);
    checkHost(submitted==&host.scanReadRequest && submitted->action==MLAN_ACT_GET);
    const uint8_t header[]={0,0,0,0,0,0,0,0,100,0,1,0,0,sizeof(ssid),'S','B','2',3,1,36};
    memcpy(body,header,sizeof(header));
    if (secure) {
        body[10]|=0x10;
        memcpy(body+sizeof(header),rsn,sizeof(rsn));
    }
    ap={};
    memcpy(ap.mac_address,bssid,6);
    ap.ssid.ssid_len=sizeof(ssid);
    memcpy(ap.ssid.ssid,ssid,sizeof(ssid));
    ap.channel=36;
    ap.rssi=52;
    ap.pbeacon_buf=body;
    ap.beacon_buf_size=sizeof(header)+(secure ? sizeof(rsn) : 0);
    auto &resp=host.scanReadData.param.scan_resp;
    resp.pscan_table=reinterpret_cast<t_u8 *>(&ap);
    resp.num_in_scan_table=1;
    finish(host.scanReadRequest);
    orchard::wifi::Beacon saved{};
    unsigned count=0;
    checkHost(Host::copyBeacon(&host,0,saved,count) && count==1 && saved.meta.rssi==-52);
    checkHost(saved.security()==(secure ? orchard::wifi::Security::wpa2 : orchard::wifi::Security::open));
}

static void scan() {
    orchard::wifi::Sweep sweep{};
    sweep.types[6]=1;
    sweep.types[36]=2;
    sweep.preserve=true;
    // A cancelled association's successful directed lookup is not discovery.
    checkHost(host.sitesValid && host.scanData.sub_command==MLAN_OID_SCAN_SPECIFIC_SSID);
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

static void join(bool secure,unsigned failPhase=0,bool changed=false,unsigned cancelAt=0) {
    checkHost(!Host::requestConnect(&host,ssid,sizeof(ssid),secure?pmk:nullptr,
                                    secure?sizeof(pmk):0,bssid));
    checkHost(host.scanData.sub_command==MLAN_OID_SCAN_SPECIFIC_SSID);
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
            if (phase==8) peer.channel=36;
            else checkHost(peer.channel==36);
            break;
        }
        if (phase==cancelAt) {
            Host::cancelBeforeAssociation(&host);
            checkHost(host.connectPending && host.connectPhase==12 && !host.published);
            checkHost(!memcmp(host.connectPassphrase,zero,sizeof(zero)));
            checkHost(Host::requestConnect(&host,ssid,sizeof(ssid),nullptr,0,bssid)==1);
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
        checkHost(Host::requestConnect(&host,ssid,sizeof(ssid),nullptr,0,bssid)==1);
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
