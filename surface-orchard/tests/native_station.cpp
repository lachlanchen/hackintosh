// SPDX-License-Identifier: GPL-2.0-only
// Drive the production gated station code, with no radio or kernel dependencies.
#include "NativeScan.hpp"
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
static void IOLockLock(bool *v) { assert(!*v); *v=true; }
static void IOLockUnlock(bool *v) { assert(*v); *v=false; }

struct Radio {
    Beacon ap{};
    uint64_t scan[4]{},join[4]{};
    unsigned count=1,starts=0,leaves=0,visible=0,signal=0,cancels=0;
    int rssi=0,reply=-1,power=-1;
    unsigned powerPolls=0, powerDelay=0;
    bool unavailable=false, leaveBusy=false;
    bool valid=true,preserved=false;
};
namespace MarvellW8897MlanHost {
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
                        const uint8_t *bssid) {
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
    bool locked=false,failed=false;
    bool *fFirmwareLock=&locked;
    Radio radio;
    Radio *fMlanContext=&radio;
    bool getMlanScanStatus(uint64_t *out) { memcpy(out,radio.scan,sizeof(radio.scan)); return true; }
    bool getMlanConnectStatus(uint64_t *out) { memcpy(out,radio.join,sizeof(radio.join)); return true; }
    bool isCommandProhibited(int) const { return false; }
    void setProperty(const char *,int) { failed=true; }
    uint32_t counts[9]{};
    void setProperty(const char *key,const void *p,size_t bytes) {
        assert(!locked && !strcmp(key,"OrchardScanTotals") && bytes==sizeof(counts));
        memcpy(counts,p,bytes);
    }
};
struct OrchardInfra : OSObject {
#include "NativeState.inc"
    std::vector<unsigned> events;
    unsigned rejected=0;
    int finalScan=-1,finalJoin=-1;
    void step(unsigned ms=50) { nowMS+=ms; tick(this,timer); }
};
bool OrchardInfra::notify(unsigned code,void *p,unsigned n) {
    assert(card && !card->locked && !stopped);
    events.push_back(code);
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

int main() {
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
        assert(f.sta.handle(Cmd::power,&on)==kIOReturnBusy);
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
