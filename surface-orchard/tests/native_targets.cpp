// SPDX-License-Identifier: GPL-2.0-only
// Compare the production binding-7 station with an isolated extension.
#define main baseline
#include "native_host.cpp"
#undef main

extern "C" void searchConfig(mlan_ioctl_req *,const uint8_t *,unsigned);
using Action=ScanWire::OrchardInfra::Request;
#ifdef ORCHARD_TARGETS
static constexpr bool filtering=true;
#else
static constexpr bool filtering=false;
#endif

static void names(uint8_t *raw,unsigned count,unsigned selected) {
    bzero(raw,5456);
    raw[64]=1; raw[84]=1; raw[92]=36; raw[96]=16;
    raw[4888]=uint8_t(count);
    for (unsigned i=0;i<count;++i) {
        uint8_t *entry=raw+4892+56*i;
        entry[0]=1;
        entry[4]=sizeof(ssid);
        memcpy(entry+8,ssid,sizeof(ssid));
        if (i!=selected) entry[9]=uint8_t(i);
    }
}

// A valid open beacon is present in the firmware table even if not
// selected. Check both the event and the join path; neither is implied
// by a successful command completion.
static void selection(unsigned count,unsigned selected,bool immediate) {
    reset();
    syncRead=immediate;
    ScanWire::OrchardInfra sta;
    sta.plan.channels[36]=1;
    sta.plan.country[0]='U'; sta.plan.country[1]='S';
    ScanWire::now=100;
    uint8_t buf[5457],*r=buf+1;
    names(r,count,selected);
    const bool allowed=!filtering || selected<count || !count;
    checkHost(!sta.handle(Action::scan,r));
    searchConfig(submitted,ssid,0);
    memset(r,0xff,5456); // No pointer into the caller's temporary payload.
    completeScan(false,allowed ? &sta : nullptr);
    ScanWire::now+=100;
    sta.tick(&sta,sta.timer);
    checkHost(sta.done==1 && sta.seen==allowed && host.siteCount==1 && !submitted);
    uint8_t join[988]{};
    join[4]=120;
    join[16]=1; join[28]=sizeof(ssid); join[532]=1;
    memcpy(join+32,ssid,sizeof(ssid));
    memcpy(join+540,bssid,6);
    join[552]=36; join[553]=0xd0;
    if (!allowed) {
        checkHost(sta.handle(Action::join,join)==kIOReturnUnsupported);
        checkHost(!submitted && !host.connectPending);
    } else {
        checkHost(!sta.handle(Action::join,join) && submitted==&host.scanRequest);
        advanceConnect(false,0,false,0);
        connected(false,immediate);
        disconnect();
    }
    checkHost(!sta.handle(Action::shutdown,nullptr));
}

static void batches(bool change) {
    reset();
    ScanWire::OrchardInfra sta;
    sta.plan.channels[36]=sta.plan.channels[149]=1;
    ScanWire::now=50;
    for (unsigned i=0;i<2;++i) {
        uint8_t raw[5456];
        names(raw,10,i && change ? 10 : 9);
        if (i) raw[92]=149;
        checkHost(!sta.handle(Action::scan,raw));
        searchConfig(submitted,ssid,0);
        checkHost(sta.continuingScan==(i && !(change && filtering)));
        finishScan();
        ScanWire::now+=200;
        sta.tick(&sta,sta.timer);
        checkHost(sta.done==i+1 && !sta.seen);
    }
}

#ifdef ORCHARD_TARGETS
static void bounds() {
    using orchard::wifi::ScanTargets;
    uint8_t buf[5458],*r=buf+1;
    names(r,10,8);
    ScanTargets t{};
    AirportWCL::ScanRequest primary{};
    checkHost(!ScanTargets::decode(nullptr,5456,primary,t));
    for (unsigned i=0;i<=5457;++i)
        checkHost(ScanTargets::decode(r,i,primary,t)==(i==5456));
    checkHost(t.count==10 && t.allows(ssid,sizeof(ssid)));
    for (unsigned n=1;n<=32;++n) {
        names(r,1,0);
        r[4896]=uint8_t(n);
        for (unsigned i=0;i<n;++i) r[4900+i]=uint8_t(255*i);
        checkHost(ScanTargets::decode(r,5456,primary,t));
        checkHost(t.allows(r+4900,n));
        for (unsigned i=0;i<n;++i) {
            r[4900+i]^=1;
            checkHost(!t.allows(r+4900,n));
            r[4900+i]^=1;
        }
    }
    for (unsigned i=0;i<10;++i) for (unsigned j=0;j<24;++j) {
        names(r,10,9);
        auto p=r+4892+56*i;
        if (j<4) p[j]=2;
        else if (j<8) p[j]=33;
        else p[32+j]=1;
        checkHost(!ScanTargets::decode(r,5456,primary,t));
    }
    for (unsigned i=0;i<8;++i) {
        reset();
        ScanWire::OrchardInfra sta;
        sta.plan.channels[36]=1;
        names(r,10,9);
        if (i<4) r[4888+i]=11;
        if (i==4) r[5452]=1;
        if (i==5) r[4896]=0;
        if (i==6) { r[28]=1; r[32]='X'; }
        if (i==7) r[5455]=1;
        checkHost(sta.handle(Action::scan,r)==kIOReturnUnsupported);
        checkHost(!submitted && !sta.window.valid && !sta.source.armed);
    }
    puts("Passed: 5457 wrong sizes, 528 binary name substitutions, 240 invalid fields and 8 refused requests.");
}
#endif

int main() {
    checkHost(!baseline());
    for (unsigned n=0;n<=10;++n) for (unsigned i=0;i<=n;++i)
        for (unsigned immediate=0;immediate<2;++immediate) selection(n,i,immediate);
    batches(true);
    batches(false);
#ifdef ORCHARD_TARGETS
    bounds();
    puts("Candidate: 112 matched selections and 20 filtered results and joins. No extra names sent.");
#else
    puts("Binding-7: 132 selections including 20 outside the additional name list.");
#endif
    return 0;
}
