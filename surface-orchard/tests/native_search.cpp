// SPDX-License-Identifier: GPL-2.0-only
// Compile with the binding-7 fixture, once before and once after the patch.
#define main baseline
#include "native_host.cpp"
#undef main

extern "C" void searchConfig(mlan_ioctl_req *,const uint8_t *,unsigned);

static void request(unsigned type,unsigned n,unsigned zero,unsigned mode) {
    reset();
    ScanWire::OrchardInfra sta;
    if (mode!=1) {
        sta.plan.country[0]='U';
        sta.plan.country[1]='S';
    }
    sta.plan.channels[6]=1;
    sta.plan.channels[36]=mode==2 ? 3 : 1;
    uint8_t raw[0x1550]{};
    raw[0x40]=uint8_t(type);
    raw[0x1c]=uint8_t(n);
    raw[0x54]=mode==3 ? 0 : 2;
    raw[0x5c]=6;
    raw[0x60]=8;
    raw[0x68]=36;
    raw[0x6c]=mode==4 ? 8 : 16;
    for (unsigned i=0;i<n;++i) raw[0x20+i]=i==zero ? 0 : uint8_t(0x81+i);
    ScanWire::now=100;
    checkHost(!sta.handle(ScanWire::OrchardInfra::Request::scan,raw));
    checkHost(submitted==&host.scanRequest && sta.source.armed);
    unsigned exact=0;
#ifdef ORCHARD_SEARCH
    if (type==1 && !mode && zero>=n) exact=n;
    orchard::wifi::Sweep associated{};
    checkHost(associated.select(sta.plan,sta.filter));
    associated.direct(sta.plan,sta.filter,false);
    associated.direct(sta.plan,sta.filter,true);
    for (auto byte:associated.exact) checkHost(!byte);
#endif
    searchConfig(submitted,raw+0x20,exact);
    finishScan();
    sta.source.armed=false;
    ScanWire::now+=300;
    sta.tick(&sta,sta.timer);
    checkHost(sta.done==1 && !sta.seen && !submitted);
}

// Active target, passive continuation, then broad discovery. The same
// host reuses scanParams; a previous name must not survive either change.
static void reuse() {
    reset();
    ScanWire::OrchardInfra sta;
    sta.plan.country[0]='U';
    sta.plan.country[1]='S';
    sta.plan.channels[36]=1;
    sta.plan.channels[6]=1;
    ScanWire::now=200;
    for (unsigned i=0;i<3;++i) {
        uint8_t raw[0x1550]{};
        raw[0x40]=i==1 ? 2 : 1;
        raw[0x54]=1;
        raw[0x5c]=i==1 ? 6 : 36;
        raw[0x60]=i==1 ? 8 : 16;
        if (i<2) {
            raw[0x1c]=sizeof(ssid);
            memcpy(raw+0x20,ssid,sizeof(ssid));
        }
        sta.expected=sta.seen=0;
        checkHost(!sta.handle(ScanWire::OrchardInfra::Request::scan,raw));
        checkHost(sta.continuingScan==(i==1));
        unsigned n=0;
#ifdef ORCHARD_SEARCH
        if (i==0) n=sizeof(ssid);
#endif
        searchConfig(submitted,ssid,n);
        if (i==1) finishScan();
        else completeScan(false,&sta);
        sta.source.armed=false;
        ScanWire::now+=300;
        sta.tick(&sta,sta.timer);
        checkHost(sta.seen==(i!=1) && sta.done==i+1 && !submitted);
        checkHost(sta.window.joinable(ScanWire::now) && host.siteCount==1);
    }
}

int main() {
    checkHost(!baseline());
    reuse();
    for (unsigned n=0;n<=32;++n) {
        for (unsigned type=1;type<=4;++type)
            for (unsigned mode=0;mode<5;++mode) request(type,n,n,mode);
        for (unsigned zero=0;zero<n;++zero) request(1,n,zero,0);
    }
#ifdef ORCHARD_SEARCH
    puts("Search: 32 exact names and 1156 undirected commands. In memory only.");
#else
    puts("Binding-7: 1188 undirected commands, including 32 active named requests.");
#endif
    return 0;
}
