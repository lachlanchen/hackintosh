// SPDX-License-Identifier: GPL-2.0-only
#include "NativeScan.hpp"
#include "PeerWindow.hpp"
#include <cassert>
#include <cstdio>
#include <initializer_list>

using namespace orchard::wifi;

// Independent sender side of the 24G720 checks in tools/native_layout.py.
namespace station_abi {
using namespace AirportWCL;
static_assert(LqmUpdate==39 && ResetInterface==49 && DriverAvailable==55 &&
              ScanResult==201 && Deauth==203 && AssocComplete==211 &&
              FirstBeacon==212 && ConnectComplete==213 && JoinAbortComplete==214 &&
              LinkStatus==216 && ScanDone==237, "station event numbers");
static_assert(SSIDPresent==2 && RSSIValid==0x4000, "station validity flags");
static_assert(sizeof(BeaconMetadata)==64 && MaxIE==2048 &&
              offsetof(BeaconMetadata,ieLength)==0 && offsetof(BeaconMetadata,channelSpec)==4 &&
              offsetof(BeaconMetadata,ssid)==6 && offsetof(BeaconMetadata,ssidLength)==38 &&
              offsetof(BeaconMetadata,channel)==39 && offsetof(BeaconMetadata,bssid)==41 &&
              offsetof(BeaconMetadata,rssi)==48 && offsetof(BeaconMetadata,interval)==56 &&
              offsetof(BeaconMetadata,capability)==58 && offsetof(BeaconMetadata,flags)==60,
              "Sequoia scan result metadata");
static_assert(sizeof(FirstBeaconEvent)==20 && sizeof(ConnectionEvent)==164 &&
              sizeof(AssociationEvent)==28 && sizeof(SequoiaLqmUpdate)==336 &&
              sizeof(ChannelInfo)==3206 && sizeof(HardwareAddress)==12, "station message sizes");
}

static const uint8_t addr[]={2,0,0,0,0,1};
static const uint8_t name[]={'t',0,'s','t'};
static uint8_t body[]={0,0,0,0,0,0,0,0, 100,0,1,0, 0,4,'t',0,'s','t', 3,1,36,
                       48,20, 1,0, 0,15,172,4, 1,0, 0,15,172,4, 1,0, 0,15,172,2, 0,0};

static void testBeacons() {
    uint8_t memory[64]={};
    assert(within(memory,64,memory+44,memory,44));
    assert(!within(memory,64,memory+44,memory+10,35));
    assert(!within(memory+1,63,memory+44,memory,1));
    assert(!within(memory,40,memory+44,memory+10,1));
    assert(!within(memory,64,memory+44,memory+12,SIZE_MAX));
    Beacon b{};
    auto decode=[&](size_t n){ return parse(b,addr,name,sizeof(name),36,-47,body,n); };
    for (size_t i=0;i<sizeof(body);++i) {
        bool wellFormed=i==18 || i==21;
        assert(decode(i)==wellFormed);
    }
    assert(!decode(SIZE_MAX));
    assert(decode(21) && b.security()==Security::open);
    assert(b.bytes()==64+9 && b.meta.channelSpec==0xd024 && b.meta.rssi==-47);
    AirportWCL::ScanRequest scan{};
    assert(b.matches(scan));
    scan.channelCount=1;
    assert(!b.matches(scan));
    scan.channels[4]=1<<4;
    assert(b.matches(scan));
    scan.ssidLength=4;
    assert(!b.matches(scan));
    memcpy(scan.ssid,name,sizeof(name));
    assert(b.matches(scan));
    AirportWCL::JoinRequest j{};
    j.lowerAuth=1; j.ssidLength=4;
    memcpy(j.ssid,name,4); memcpy(j.bssid,addr,6);
    assert(b.selected(j));
    j.bssid[5]=2;
    assert(!b.selected(j));
    j.bssid[5]=1;
    assert(decode(sizeof(body)) && b.security()==Security::unknown && !b.selected(j));
    body[10]=0x11;
    assert(decode(21) && b.security()==Security::unknown && !b.selected(j));
    assert(decode(sizeof(body)) && b.security()==Security::wpa2 && !b.selected(j));
    j.upperAuth=8; j.keyLength=32; j.keyCipher=6;
    assert(b.selected(j));
    j.upperAuth=2;
    assert(!b.selected(j));
    j.upperAuth=8; j.channelSpec=0xd028;
    assert(!b.selected(j));
    j.channelSpec=0xd024; j.rsnLength=22;
    memcpy(j.rsn,body+21,22);
    assert(b.selected(j));
    j.rsn[20]=0x40;
    assert(!b.selected(j));
    body[41]=0x40;
    assert(decode(sizeof(body)) && b.security()==Security::unknown);
    body[41]=0;
    body[20]=1;
    assert(!decode(sizeof(body)));
    body[20]=36;
    body[10]=1;
    body[15]=1;
    assert(!decode(sizeof(body)));
    body[15]=0;
    assert(!parse(b,addr,name,4,0,-47,body,21));
    assert(!parse(b,addr,name,4,36,255,body,21));
    assert(!parse(b,addr,name,33,36,-47,body,21));
    assert(!parse(b,addr,name,4,36,-47,nullptr,21));
    puts("WCL scan projection and open/WPA2 candidate matching passed (synthetic).");
}

static void testChannels() {
    ChannelPlan plan{};
    AirportWCL::ChannelInfo legacy{};
    AirportWCL::NativeChannelInfo modern{};
    AirportWCL::ScanRequest req{};
    Sweep s{};
    assert(!plan.fill(legacy) && !plan.fill(modern));
    assert(!plan.allowed(UINT32_MAX) && !plan.known() && !s.select(plan,req));
    plan.channels[1]=1;
    plan.channels[13]=3;
    plan.channels[36]=1;
    plan.channels[52]=7;
    plan.channels[100]=0x81;
    plan.channels[165]=1;
    plan.channels[164]=1; // not a valid 5 GHz channel
    assert(plan.fill(legacy) && plan.fill(modern));
    assert(legacy.count==5 && modern.count==5);
    assert(!modern.country[0] && !legacy.country[0]);
    plan.country[0]='C'; plan.country[1]='A';
    assert(plan.known() && plan.fill(legacy) && plan.fill(modern));
    assert(!memcmp(legacy.country,modern.country,2) && legacy.country[1]=='A');
    assert(legacy.channels[3].flags==6 && legacy.channels[3].channel==52 && modern.dfs[3]);
    assert(!plan.allowed(100) && plan.passive(13) && !plan.dfs(13));
    assert(modern.passive[3] && !modern.supports80MHz[3]);
    for (unsigned i=0;i<legacy.count;++i)
        assert(legacy.channels[i].channelSpec==modern.channelSpec[i]);
    req.type=1;
    assert(s.select(plan,req) && s.types[1]==1 && s.types[13]==2 && s.types[52]==2);
    req.type=2;
    assert(s.select(plan,req));
    for (unsigned i=0;i<sizeof(s.types);++i) assert(s.types[i]==(plan.allowed(i)?2:0));
    req.channelCount=1;
    assert(!s.select(plan,req));
    req.channels[4]=16;
    assert(s.select(plan,req) && s.types[36]==2 && !s.types[13]);
    puts("WCL channel formats, firmware restrictions and passive scans passed.");
}

static void testSeries() {
    uint8_t caps[19];
    memset(caps,0xff,sizeof(caps));
    stationCapabilities(caps);
    const uint8_t expected[19]={8,64,0,0,0,64};
    assert(!memcmp(caps,expected,sizeof(caps)));
    ChannelPlan plan{};
    plan.channels[6]=plan.channels[36]=plan.channels[149]=1;
    plan.channels[52]=5;
    AirportWCL::ScanRequest r{};
    r.type=r.channelCount=1;
    r.ssidLength=4;
    memcpy(r.ssid,name,4);
    Sweep s{};
    ScanWindow w{};
    auto start=[&](unsigned ch,uint64_t ms,bool extend) {
        memset(r.channels,0,sizeof(r.channels));
        r.channels[ch/8]=1U<<(ch%8);
        assert(s.select(plan,r));
        w.begin(r,s,ms);
        assert(s.preserve==extend && !w.joinable(ms));
        w.valid=true;
    };
    start(6,100,false);
    start(36,4300,true);
    r.type=2;
    start(52,10099,true);
    assert(w.visible.channelCount==3 && s.types[52]==2);
    start(149,10100,false);
    assert(w.visible.channelCount==1);
    start(149,10101,false);
    r.bssid[0]=2;
    start(6,10102,false);
    r.ssid[3]^=1; // embedded NUL before changed byte
    start(36,10103,false);
    start(52,10,false);
    assert(!w.joinable(9) && w.joinable(60009) && !w.joinable(60010));
    w.valid=false;
    start(6,11,false);
    r.channelCount=0;
    assert(s.select(plan,r));
    w.begin(r,s,12);
    assert(!s.preserve && w.visible.channelCount==4);
    puts("WCL capability bytes and disjoint, filtered, time-bounded scan series passed.");
}

static void testWire() {
    uint8_t request[0x1550]{};
    AirportWCL::ScanRequest scan{};
    request[0x40]=1;
    request[0x54]=1;
    request[0x5c]=36;
    request[0x60]=0x10;
    assert(!AirportWCL::decodeScan(request,0x63,scan));
    assert(AirportWCL::decodeScan(request,sizeof(request),scan) && scan.channels[4]==16);
    request[0x61]=0x20;
    assert(AirportWCL::decodeScan(request,sizeof(request),scan) && !scan.channels[4]);
    request[0x55]=2;
    assert(!AirportWCL::decodeScan(request,sizeof(request),scan));
    uint8_t assoc[0x2cc]{};
    AirportWCL::JoinRequest j{};
    assoc[0x10]=1;
    assoc[0x1c]=4;
    memcpy(assoc+0x20,name,4);
    assoc[0x214]=1;
    memcpy(assoc+0x21c,addr,6);
    Beacon b{};
    assert(parse(b,addr,name,4,36,-58,body,21));
    for (size_t i=0;i<0x22a;++i) assert(!AirportWCL::decodeJoin(assoc,i,j));
    assert(AirportWCL::decodeJoin(assoc,sizeof(assoc),j) && b.selected(j));
    assoc[0x14]=8;
    assert(AirportWCL::decodeJoin(assoc,sizeof(assoc),j) && !b.selected(j));
    assoc[0x44]=33;
    assert(!AirportWCL::decodeJoin(assoc,sizeof(assoc),j));
    assoc[0x44]=32;
    assoc[0x48]=6;
    assert(AirportWCL::decodeJoin(assoc,sizeof(assoc),j) && !b.selected(j));
    assoc[0x21c]|=1;
    assert(!AirportWCL::decodeJoin(assoc,sizeof(assoc),j));
    memset(&j,0x5a,sizeof(j));
    eraseJoin(j);
    for (size_t i=0;i<sizeof(j);i++) assert(!reinterpret_cast<uint8_t *>(&j)[i]);
    puts("WCL scan/join bounds, candidate filtering and auth separation passed.");
}

static void testPeerWindow() {
    ChannelPlan p{};
    p.country[0]='U'; p.country[1]='S';
    p.channels[6]=p.channels[36]=1;
    p.channels[52]=5; p.channels[149]=3;
    PeerWindow clock;
    PeerWindow::Budget b{100,20000,2000,1500,36,6,true,true,true};
    PeerWindow::Lease l{42,1};
    auto reject=[&](PeerWindow::Budget bad) {
        assert(!clock.begin(p,bad,bad.slotStartUs,l) && l.token==42 && l.durationMs==1);
    };
    auto bad=b; bad.stationIdle=false; reject(bad);
    bad=b; bad.separateAddressVerified=false; reject(bad);
    bad=b; bad.timedArrivalVerified=false; reject(bad);
    bad=b; bad.homeDueUs=4599; reject(bad);
    bad=b; bad.homeDueUs=0; reject(bad);
    bad=b; bad.maxStartUs=UINT32_MAX; reject(bad);
    bad=b; bad.slotStartUs=UINT64_MAX-1; bad.homeDueUs=UINT64_MAX; reject(bad);
    bad=b; bad.maxReturnUs=0; reject(bad);
    bad=b; bad.peer=52; reject(bad);
    bad=b; bad.peer=149; reject(bad);
    bad=b; bad.peer=36; reject(bad);
    bad=b; bad.peer=255; reject(bad);
    p.country[0]=0; reject(b); p.country[0]='U';
    assert(!clock.begin(p,b,99,l));
    assert(clock.begin(p,b,100,l) && l.durationMs==12);
    assert(clock.settled(l,true,100));
    assert(!clock.active(l.token,6,101) && !clock.arrived(l.token+1,6,101));
    assert(!clock.arrived(l.token,6,2101)); // One microsecond too late.
    assert(!clock.restored(l.token,36,2100) && !clock.begin(p,b,2200,l));
    assert(clock.restored(l.token,36,2200));
    const uint64_t stale=l.token;
    assert(clock.begin(p,b,2300,l) && !clock.arrived(stale,6,2350));
    assert(!clock.arrived(l.token,36,2500));
    assert(!clock.restored(l.token,36,2501));
    assert(!clock.settled(l,true,2502) && clock.returning());
    assert(clock.restored(l.token,36,2700));
    assert(clock.begin(p,b,2800,l) && clock.arrived(l.token,6,3000));
    assert(!clock.active(l.token,6,3001) && clock.settled(l,true,3002));
    clock.cancel(stale,3100);
    assert(clock.active(l.token,6,3200));
    clock.cancel(l.token,3201);
    assert(!clock.active(l.token,6,3202) && !clock.restored(l.token,6,3202));
    assert(clock.restored(l.token,36,3300));
    assert(clock.begin(p,b,3300,l) && clock.arrived(l.token,6,3400));
    assert(clock.settled(l,true,3400));
    assert(!clock.active(l.token,6,3399) && !clock.active(l.token,6,3401));

    unsigned exercised=0;
    for (unsigned offset=0;offset<PeerWindow::slotUs;++offset) {
        const uint64_t now=b.slotStartUs+offset, start=now+b.maxStartUs;
        for (uint64_t due : {uint64_t(8500),uint64_t(20000)}) {
            PeerWindow test;
            b.homeDueUs=due;
            const uint64_t slotEnd=b.slotStartUs+PeerWindow::slotUs;
            const uint64_t limit=due<slotEnd ? due : slotEnd;
            const bool fits=start+1000+b.maxReturnUs<=limit;
            assert(test.begin(p,b,now,l)==fits);
            if (!fits) continue;
            const uint64_t end=start+l.durationMs*1000;
            assert(end+b.maxReturnUs<=limit && end+b.maxReturnUs+1000>limit);
            assert(test.settled(l,true,now) && test.arrived(l.token,6,start));
            assert(!test.fits(l.token,6,start,0) && test.fits(l.token,6,start,l.durationMs*1000));
            assert(!test.fits(l.token,6,end-1,2) && test.fits(l.token,6,end-1,1));
            assert(!test.active(l.token,6,end) && !test.begin(p,b,end,l));
            assert(test.restored(l.token,36,end+b.maxReturnUs));
            ++exercised;
            PeerWindow late, early, silent;
            assert(late.begin(p,b,now,l) && late.arrived(l.token,6,start));
            assert(!late.tick(l.token+1,UINT64_MAX) && late.tick(l.token,end));
            assert(late.returning() && !late.missed());
            late.cancel(l.token,end+1);
            assert(!late.restored(l.token,36,end+b.maxReturnUs+1) && late.missed());
            assert(!late.restored(l.token,36,end) && !late.active(l.token,6,end-1));
            auto future=b;
            future.slotStartUs=slotEnd;
            future.homeDueUs=slotEnd+PeerWindow::slotUs;
            assert(!late.begin(p,future,slotEnd+1,l));
            assert(early.begin(p,b,now,l) && early.arrived(l.token,6,now));
            const auto earlyEnd=now+l.durationMs*1000;
            assert(!early.tick(l.token,earlyEnd+b.maxReturnUs+1) && early.missed());
            assert(silent.begin(p,b,now,l) && silent.tick(l.token,start) && !silent.returning());
            assert(silent.tick(l.token,start+1) && silent.returning());
            assert(!silent.tick(l.token,start+b.maxReturnUs+1) && silent.missed());
        }
    }
    PeerWindow interrupted, backwards;
    assert(interrupted.begin(p,b,100,l) && interrupted.arrived(l.token,6,200));
    assert(interrupted.settled(l,true,200));
    interrupted.cancel(l.token,201);
    assert(!interrupted.restored(l.token,6,300) && !interrupted.restored(l.token,36,299));
    assert(interrupted.restored(l.token,36,201+b.maxReturnUs));
    assert(backwards.begin(p,b,100,l) && backwards.tick(l.token,120));
    assert(!backwards.tick(l.token,119) && backwards.missed());
    PeerWindow edge;
    b.slotStartUs=UINT64_MAX-PeerWindow::slotUs;
    b.homeDueUs=UINT64_MAX;
    b.maxReturnUs=PeerWindow::slotUs-b.maxStartUs-12000;
    assert(edge.begin(p,b,b.slotStartUs,l) && l.durationMs==12);
    assert(edge.settled(l,true,b.slotStartUs));
    assert(edge.arrived(l.token,6,b.slotStartUs+b.maxStartUs));
    assert(edge.tick(l.token,UINT64_MAX) && edge.returning());
    assert(edge.restored(l.token,36,UINT64_MAX));
    printf("Peer window: 32768 timing cases, %u bounded leases with late, early and silent events.\n",exercised);
}

#ifdef ORCHARD_PERSONAL
#include "native_personal.inc"
#endif

#ifdef ORCHARD_HOTSPOT_TEST
#include "native_hotspot.hpp"
static void testHotspot() {
    uint8_t frame[80]{};
    memcpy(frame,body,21);
    frame[10]=0x11;
    auto ie=frame+21;
    memcpy(ie,dualPersonal,sizeof(dualPersonal));
    AirportWCL::JoinRequest j{};
    j.lowerAuth=1; j.upperAuth=8; j.keyLength=32; j.keyCipher=6;
    j.ssidLength=sizeof(name);
    memcpy(j.ssid,name,sizeof(name));
    memcpy(j.bssid,addr,sizeof(addr));
    Beacon b{};
    auto accepted=[&]() {
        return parse(b,addr,name,sizeof(name),36,-47,frame,23+ie[1]) && b.selected(j);
    };
    for (unsigned order=0;order<2;++order) {
        ie[19]=order ? 8 : 2;
        ie[23]=order ? 2 : 8;
        for (unsigned n=0;n<=30;++n) {
            ie[1]=n;
            assert(accepted()==(n==24 || n==26 || n==30));
        }
        for (unsigned i=2;i<sizeof(dualPersonal);++i) {
            if (i==25) continue;
            const uint8_t change=i==24 ? 0x40 : 1;
            ie[i]^=change;
            assert(!accepted());
            ie[i]^=change;
        }
        assert(accepted());
        for (unsigned auth=0;auth<=0xffff;++auth) {
            j.upperAuth=auth;
            assert(b.selected(j)==(auth==8 || auth==10));
        }
        j.upperAuth=8;
        memcpy(j.rsn,dualPersonal,sizeof(dualPersonal));
        j.rsnLength=sizeof(dualPersonal);
        assert(!b.selected(j));  // A dual advertisement is NOT a client override.
        memcpy(j.rsn,body+21,22);
        j.rsnLength=22;
        assert(b.selected(j));
        j.rsnLength=0;
    }
    memcpy(ie,body+21,22);
    ie[19]=8; ie[20]=0x80;
    assert(!accepted()); // SAE only
    puts("Hotspot: both advertised suite orders; WPA2 requests only, no SAE or mixed client override.");
}
#endif

int main() {
    testBeacons();
#ifdef ORCHARD_PERSONAL
    testPersonal();
#endif
#ifdef ORCHARD_HOTSPOT_TEST
    testHotspot();
#endif
    testChannels();
    testSeries();
    testWire();
    testPeerWindow();
}
