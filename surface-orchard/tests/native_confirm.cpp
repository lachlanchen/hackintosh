// SPDX-License-Identifier: GPL-2.0-only
// A WCL selection, directed confirmation, and MLAN FIND_BSS response.
// Only in-memory data. Stop before any simulated association can complete.
#define main baseline
#include "native_host.cpp"
#undef main

extern "C" void findCandidate(mlan_ioctl_req *,int);
#ifdef ORCHARD_START
extern "C" void startCandidate(void *,mlan_ioctl_req *);
#endif
#ifdef ORCHARD_PERSONAL
extern "C" void applyPersonal(void *,mlan_ioctl_req *,unsigned);
extern "C" t_u16 testRead16(const void *p) { return Host::read16(p); }
extern "C" void checkCompanion(void *,unsigned,int);
static bool mixed;
#endif

enum class Change {
    none, moved, wrongChannel, zeroChannel, wrongBand, otherBand, wrongRow, noRow,
    highRow, wrongName, shortName, longName, differentPeer, security, count
};

static void reply(unsigned row,unsigned channel,bool secure,ScanWire::OrchardInfra *sta=nullptr) {
    checkHost(scanReset(sizeof(BSSDescriptor_t),sizeof(mlan_scan_resp))==host.adapter);
    // Suppressed names preceding the candidate are absent from the
    // station list, but keep their original indices in the raw MLAN table.
    uint8_t hidden[]={0,0,0,0,0,0,0,0,100,0,1,0,0,0,3,1,6};
    for (unsigned i=1;i<row;++i) {
        uint8_t id[]={2,0,0,0,1,uint8_t(i)};
        scanStore(i-1,6,-55,true,id,hidden,sizeof(hidden));
    }
    uint8_t body[96]={0,0,0,0,0,0,0,0,100,0,1,0,0,sizeof(ssid),'S','B','2',3,1,uint8_t(channel)};
    unsigned n=20;
    if (secure) {
        body[10]|=0x10;
        memcpy(body+n,rsn,sizeof(rsn));
        n+=sizeof(rsn);
    }
#ifdef ORCHARD_PERSONAL
    const uint8_t rates[]={1,3,12,24,48};
    const uint8_t wpa[]={221,22,0,80,242,1,1,0,0,80,242,4,1,0,0,80,242,4,1,0,0,80,242,2};
    memcpy(body+n,rates,sizeof(rates));
    n+=sizeof(rates);
    if (secure && mixed) {
        memcpy(body+n,wpa,sizeof(wpa));
        n+=sizeof(wpa);
    }
#endif
    scanStore(row-1,channel,-52,true,bssid,body,n);
    if (sta) sta->expect(-52,channel,bssid,body,n);
    finishScan();
    checkHost(host.siteCount==1 && host.scanCount==row);
}

static bool confirm(unsigned row,unsigned selected,bool secure,bool immediate,bool specify,Change fault) {
    reset();
    syncRead=immediate;
    using Request=ScanWire::OrchardInfra::Request;
    ScanWire::OrchardInfra sta;
    ScanWire::now=100;
    sta.plan.channels[selected]=sta.plan.channels[149]=1;
    uint8_t raw[0x1550]{};
    raw[0x40]=1; raw[0x54]=1; raw[0x5c]=selected; raw[0x60]=selected>14 ? 16 : 8;
    checkHost(!sta.handle(Request::scan,raw));
    reply(1,selected,secure,&sta);
    ScanWire::now+=1200;
    sta.tick(&sta,sta.timer);
    checkHost(sta.seen==1 && sta.done==1);
    uint8_t selection[988]{};
    selection[16]=1; selection[28]=sizeof(ssid); selection[532]=1;
    memcpy(selection+32,ssid,sizeof(ssid));
    memcpy(selection+540,bssid,6);
    if (specify) {
        selection[552]=selected;
        selection[553]=selected>14 ? 0xd0 : 0x10;
    }
    if (secure) {
        selection[20]=8; selection[68]=sizeof(pmk); selection[72]=6;
#ifdef ORCHARD_PERSONAL
        if (mixed) selection[20]|=2;
#endif
        memcpy(selection+80,pmk,sizeof(pmk));
    }
    checkHost(!sta.handle(Request::join,selection) && !sta.window.valid);
    bzero(selection,sizeof(selection));
    const unsigned channel=fault==Change::moved ? 149 : selected;
    reply(row,channel,secure!=(fault==Change::security));
    for (unsigned attempt=0;attempt<8;++attempt) {
        pump();
        if (!submitted) break;
        checkHost(submitted==&host.connectRequest && !host.associated && !host.published);
        const auto phase=host.connectRequestPhase;
        auto &p=host.connectBss.param.ssid_bssid;
        if (phase==9) {
            checkHost(host.connectBss.sub_command==MLAN_OID_BSS_START);
            if (fault==Change::none) {
                checkHost(p.idx==row && p.channel==selected && !memcmp(p.bssid,bssid,6));
                checkHost(p.ssid.ssid_len==sizeof(ssid) && !memcmp(p.ssid.ssid,ssid,sizeof(ssid)));
#ifdef ORCHARD_START
                startCandidate(host.adapter,submitted);
#endif
            }
            finish(host.connectRequest,MLAN_STATUS_FAILURE);
            return true;
        }
        checkHost(phase>=2 && phase<=8);
#ifdef ORCHARD_PERSONAL
        if (phase<8) applyPersonal(host.adapter,submitted,phase);
#endif
        if (phase==8) {
            checkHost(host.connectBss.sub_command==MLAN_OID_BSS_FIND_BSS);
            findCandidate(submitted,secure);
#ifdef ORCHARD_PERSONAL
            checkCompanion(host.adapter,row,mixed && secure);
#endif
            checkHost(p.idx==row && p.channel==channel && p.bss_band==(channel>14 ? BAND_A : BAND_G));
            switch (fault) {
                case Change::wrongChannel: p.channel=149; break;
                case Change::zeroChannel: p.channel=0; break;
                case Change::wrongBand: p.bss_band=channel>14 ? BAND_G : BAND_A; break;
                case Change::otherBand: p.channel=channel>14 ? 6 : 36; break;
                case Change::wrongRow: p.idx=row==1 ? 2 : 1; break;
                case Change::noRow: p.idx=0; break;
                case Change::highRow: p.idx=0x10000+row; break;
                case Change::wrongName: p.ssid.ssid[0]^=1; break;
                case Change::shortName: --p.ssid.ssid_len; break;
                case Change::longName: p.ssid.ssid_len=33; break;
                case Change::differentPeer: p.bssid[5]^=1; break;
                default: break;
            }
        }
        finish(host.connectRequest);
    }
    const uint8_t empty[32]{};
    checkHost(host.connectPhase==12 && !host.connectPending && !host.associated && !host.published);
    checkHost(!memcmp(host.connectPassphrase,empty,sizeof(empty)) && !connectJob.queued && !sta.up);
    return false;
}

int main() {
    checkHost(!baseline());
#ifdef ORCHARD_CONFIRM
    reset();
    checkHost(Host::requestConnect(&host,ssid,sizeof(ssid),nullptr,0,bssid)==2);
    checkHost(Host::requestConnect(&host,ssid,sizeof(ssid),nullptr,0,bssid,37)==2);
    checkHost(Host::requestConnect(&host,ssid,sizeof(ssid),nullptr,0,nullptr,36)==2);
    checkHost(!submitted && !host.connectPending);
#endif
    unsigned unchanged=0,mismatches=0;
    const unsigned rows[]={1,2,200};
    for (auto row:rows) for (unsigned mode=0;mode<16;++mode)
        for (unsigned i=0;i<unsigned(Change::count);++i) {
            const auto change=Change(i);
            const auto ok=confirm(row,mode&4 ? 6 : 36,mode&1,mode&2,mode&8,change);
            if (!i) {
                checkHost(ok);
                ++unchanged;
            } else {
                mismatches+=ok;
#ifdef ORCHARD_CONFIRM
                checkHost(!ok);
#else
                checkHost(ok==(change!=Change::differentPeer && change!=Change::security));
#endif
            }
        }
    checkHost(unchanged==48);
#ifdef ORCHARD_CONFIRM
    checkHost(!mismatches);
    puts("Confirm: 48 matching lookups reached BSS_START. All 624 changes rejected.");
#ifdef ORCHARD_START
    puts("Start: 48 matching table rows reached the simulated association boundary. 576 stale rows rejected.");
#endif
#ifdef ORCHARD_PERSONAL
    mixed=true;
    for (auto row:rows) for (unsigned mode=0;mode<8;++mode) {
        checkHost(confirm(row,mode&4 ? 6 : 36,true,mode&2,mode&1,Change::none));
        checkHost(!confirm(row,mode&4 ? 6 : 36,true,mode&2,mode&1,Change::security));
    }
    puts("Mixed: 24 WPA2-only association commands; 24 changed security confirmations refused.");
#endif
#else
    checkHost(mismatches==528);
    puts("Binding-7: 48 matching and 528 changed selections reached simulated BSS_START.");
#endif
}
