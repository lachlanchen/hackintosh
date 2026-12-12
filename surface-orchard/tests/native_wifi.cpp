// SPDX-License-Identifier: GPL-2.0-only
#include "NativeScan.hpp"
#include <cassert>
#include <cstdio>

using namespace orchard::wifi;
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

int main() {
    testBeacons();
    testChannels();
    testWire();
}
