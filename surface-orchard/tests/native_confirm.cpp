// SPDX-License-Identifier: GPL-2.0-only
// A WCL selection, directed confirmation, and MLAN FIND_BSS response.
// Only in-memory data. ORCHARD_RELEASE also feeds the vendor response and port event.
#ifdef ORCHARD_RELEASE
#define mlan_ioctl simulated_ioctl
#endif
#define main baseline
#include "native_host.cpp"
#undef main
#ifdef ORCHARD_HOTSPOT_TEST
#include "native_hotspot.hpp"
static bool hotspot;
#endif
#ifdef ORCHARD_RELEASE
#undef mlan_ioctl
#endif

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
#ifdef ORCHARD_CHANNEL
#include "native_channel.inc"
static bool metadata,legacy;
#endif
#ifdef ORCHARD_SESSION
static bool partial;
#endif
#ifdef ORCHARD_RELEASE
extern "C" void stationInit(void *);
extern "C" void stationResponse(void *,mlan_ioctl_req *,int);
extern "C" void stationRelease(void *);
extern "C" void stationTraffic(void *,unsigned);
extern "C" void stationLeave(void *,mlan_ioctl_req *);
extern "C" void stationDone(void *);
extern "C" void stationEvent(mlan_event *e) {
    checkHost(Host::completionEvent(&host,e)==MLAN_STATUS_SUCCESS);
}
extern "C" void hostFlush() {
    Call job{};
    checkHost(!host.rxCall);
    host.rxCall=reinterpret_cast<thread_call_t>(&job);
    event(MLAN_EVENT_ID_DRV_DEFER_RX_WORK);
    checkHost(job.queued);
    job.queued=false;
    Host::rxCallFired(&host,nullptr);
    checkHost(!job.queued);
    host.rxCall=nullptr;
}

// The host sees its normal aligned allocation and packet-copy interfaces.
extern "C" void *malloc(size_t);
extern "C" void free(void *);
static unsigned activePackets;
extern "C" void *IOMalloc(vm_size_t n) {
    void *p=malloc(n);
    checkHost(p && n>sizeof(Host::Allocation));
    ++activePackets;
    return p;
}
extern "C" void IOFree(void *p,vm_size_t n) {
    checkHost(p && n>sizeof(Host::Allocation) && activePackets);
    --activePackets;
    free(p);
}
extern "C" errno_t mbuf_copydata(mbuf_t source,size_t first,size_t length,void *out) {
    checkHost(!first && source && out && length>=14 && length<=1514);
    memcpy(out,source,length);
    return 0;
}
extern "C" void hostSend(uint8_t *bytes,unsigned n) {
    checkHost(host.published && !mainJob.queued && !activePackets);
    auto mb=reinterpret_cast<mbuf_t>(bytes);
    checkHost(!Host::sendEthernetFrame(&host,mb,13) && !Host::sendEthernetFrame(&host,mb,1515));
    checkHost(Host::sendEthernetFrame(&host,mb,n) && mainJob.queued && activePackets==1);
    mainJob.queued=false;
}
extern "C" void hostSent(mlan_buffer *packet) {
    checkHost(activePackets==1 && Host::packetDataWithinAllocation(packet));
    checkHost(Host::completionPacket(&host,packet,MLAN_STATUS_SUCCESS)==MLAN_STATUS_SUCCESS);
    checkHost(!activePackets);
}

static unsigned openLinks,secureLinks;
#ifdef ORCHARD_RECOVERY
extern "C" void verifySelectedScan(mlan_ioctl_req *,const uint8_t *,unsigned);
extern "C" void stationReject(void *,mlan_ioctl_req *,unsigned,unsigned,unsigned);
using Outcome=Host::StationAssociation;
struct FailedAssociation {
    unsigned cap,code,aid;
    Outcome::Reason reason;
};
static const FailedAssociation *failure;
#endif
static void handoff(ScanWire::OrchardInfra &sta,bool secure,bool early,unsigned channel) {
    stationResponse(host.adapter,submitted,secure);
    checkHost(host.associated && host.connectPending && !host.published && !sta.up);
    checkHost(bool(host.authorized)==!secure);
    if (secure && early) stationRelease(host.adapter);
    checkHost(!Host::publishLink(&host,bssid));
    finish(host.connectRequest);
    if (secure && !early) {
        checkHost(!host.authorized && !Host::beaconSignal(&host,true) && !submitted);
        checkHost(!Host::publishLink(&host,bssid));
        stationRelease(host.adapter);
    }
    checkHost(host.authorized && !host.published && !sta.connected);
    sta.tick(&sta,sta.timer);
    checkHost(!sta.up && !sta.connected && submitted==&host.signalRequest);
    host.signalData.param.signal.bcn_rssi_last=-47;
    finish(host.signalRequest);
    ScanWire::now+=50;
    sta.tick(&sta,sta.timer);
    using Request=ScanWire::OrchardInfra::Request;
    checkHost(sta.up && sta.connected==5 && host.published && !sta.handle(Request::linked,nullptr));
    orchard::wifi::Beacon current{};
    checkHost(!sta.handle(Request::bss,&current) && current.meta.channel==channel);
    checkHost(current.meta.rssi==-47 && !memcmp(current.meta.bssid,bssid,6));
    stationTraffic(host.adapter,channel);
#ifdef ORCHARD_SESSION
    t_u32 stats[16]{};
    host.metrics.snapshot(stats);
    const unsigned n=sta.joins.connected;
    checkHost(stats[0]==1 && stats[1]==9*n && stats[2]==3*n && stats[3]==3*n && !stats[4]);
    checkHost(stats[7]==12*n && !stats[8] && !stats[9] && stats[10]==n);
    checkHost(stats[11]<=n && stats[11]>=unsigned(secure) && stats[12]+1==n);
    checkHost(stats[13]==n && !stats[14] && !stats[15]);
#endif
    if (secure) ++secureLinks; else ++openLinks;
}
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
    bool extended=true;
#ifdef ORCHARD_CHANNEL
    if (metadata) {
        n-=3; // No DS IE. Channel comes from the firmware's scan record.
        extended=!legacy;
        if (row!=1) {
            body[n]=61;
            body[n+1]=22;
            body[n+2]=uint8_t(channel);
            n+=24;
        }
    }
#endif
    if (secure) {
        body[10]|=0x10;
#ifdef ORCHARD_HOTSPOT_TEST
        if (hotspot) {
            memcpy(body+n,dualPersonal,sizeof(dualPersonal));
            n+=sizeof(dualPersonal);
        } else
#endif
        {
            memcpy(body+n,rsn,sizeof(rsn));
            n+=sizeof(rsn);
        }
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
    scanStore(row-1,channel,-52,extended,bssid,body,n);
    if (sta) sta->expect(-52,channel,bssid,body,n);
    finishScan();
    checkHost(host.siteCount==1 && host.scanCount==row);
}

static bool confirmOn(ScanWire::OrchardInfra &sta,unsigned row,unsigned selected,bool secure,
                      bool immediate,bool specify,Change fault) {
    syncRead=immediate;
    using Request=ScanWire::OrchardInfra::Request;
    const auto previous=sta.done;
    sta.plan.channels[selected]=sta.plan.channels[149]=1;
    uint8_t raw[0x1550]{};
    raw[0x40]=1; raw[0x54]=1; raw[0x5c]=selected; raw[0x60]=selected>14 ? 16 : 8;
    checkHost(!sta.handle(Request::scan,raw));
    reply(1,selected,secure,&sta);
    ScanWire::now+=1200;
    sta.tick(&sta,sta.timer);
    checkHost(sta.seen==previous+1 && sta.done==previous+1);
#ifdef ORCHARD_SESSION
    if (partial) {
        ScanWire::now+=11000;
        raw[0x5c]=149;
        raw[0x60]=16;
        checkHost(!sta.handle(Request::scan,raw));
        checkHost(scanReset(sizeof(BSSDescriptor_t),sizeof(mlan_scan_resp))==host.adapter);
        finishScan();
        ScanWire::now+=1200;
        sta.tick(&sta,sta.timer);
        checkHost(sta.seen==1 && sta.done==2 && sta.window.valid && !sta.continuingScan);
        checkHost(!host.scanCount && !host.siteCount);
    }
#endif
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
#ifdef ORCHARD_RECOVERY
    verifySelectedScan(submitted,bssid,selected);
#endif
#ifdef ORCHARD_SESSION
    checkHost(sta.fromHistory==partial && bool(sta.target.meta.ieLength)!=partial);
#endif
    bzero(selection,sizeof(selection));
    const unsigned channel=fault==Change::moved ? 149 : selected;
    reply(row,channel,secure!=(fault==Change::security));
#ifdef ORCHARD_RELEASE
    if (fault==Change::none && !previous) stationInit(host.adapter);
#endif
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
#ifdef ORCHARD_RELEASE
#ifdef ORCHARD_RECOVERY
                if (failure) {
                    stationReject(host.adapter,submitted,failure->cap,failure->code,failure->aid);
                    checkHost(!host.associated && !host.authorized && host.connectPending);
                    finish(host.connectRequest,MLAN_STATUS_FAILURE);
                    checkHost(!host.connectPending && host.connectPhase==12 && !host.published);
                    t_u32 summary[Outcome::count+2]{};
                    host.association.snapshot(summary);
                    checkHost(summary[0]==1 && summary[1]==(failure->reason ?
                        (unsigned(failure->reason)<<16)|failure->code : 0));
                    for (unsigned n=0;n<Outcome::count;++n)
                        checkHost(summary[n+2]==unsigned(n==failure->reason));
                    return false;
                }
#endif
                handoff(sta,secure,immediate,selected);
                return true;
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
#ifdef ORCHARD_SESSION
    t_u32 stats[16]{};
    host.metrics.snapshot(stats);
    const bool rescan=fault==Change::moved || fault==Change::security;
    checkHost(stats[0]==1 && stats[13]==unsigned(!rescan) && stats[14]==1);
    checkHost(stats[15]==(rescan ? Host::StationMetrics::changed : Host::StationMetrics::lookupChanged));
#endif
    checkHost(!memcmp(host.connectPassphrase,empty,sizeof(empty)) && !connectJob.queued && !sta.up);
    return false;
}

static bool confirm(unsigned row,unsigned selected,bool secure,bool immediate,bool specify,Change fault) {
    reset();
    ScanWire::now=100;
    ScanWire::OrchardInfra sta;
    const bool ok=confirmOn(sta,row,selected,secure,immediate,specify,fault);
#ifdef ORCHARD_RELEASE
    if (ok) stationDone(host.adapter);
#endif
    return ok;
}

#ifdef ORCHARD_RELEASE
static void reconnect(bool initial,bool next,bool early,unsigned channel) {
    reset();
    ScanWire::now=100;
    ScanWire::OrchardInfra sta;
    checkHost(confirmOn(sta,2,channel,initial,early,true,Change::none));
    const auto generation=host.linkGeneration;
    using Request=ScanWire::OrchardInfra::Request;
    checkHost(!sta.handle(Request::leave,nullptr) && submitted==&host.leaveRequest && host.leavePending);
    if (early) finish(host.leaveRequest);
    stationLeave(host.adapter,&host.leaveRequest);
    checkHost(!host.associated && !host.authorized && !host.published && host.linkGeneration!=generation);
    ScanWire::now+=50;
    sta.tick(&sta,sta.timer);
    checkHost(!sta.up && !sta.connected && !sta.window.valid);
    if (!early) finish(host.leaveRequest);
    checkHost(!host.leavePending && !submitted);
    ScanWire::now+=62000;
    checkHost(confirmOn(sta,1,channel,next,!early,false,Change::none));
    checkHost(sta.joins.submitted==2 && sta.joins.connected==2);
    stationDone(host.adapter);
}
#endif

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
#ifdef ORCHARD_RELEASE
    checkHost(openLinks==24 && secureLinks==48);
    puts("MLAN replies: 24 open and 48 WPA2 links after vendor responses, port release and fresh signal. Simulated.");
    puts("Synthetic firmware: one PMK SET and name-only lookup per WPA2 link. Empty cache rejected. Cold open skipped both.");
    puts("Simulated traffic: 216 TX, 432 RX, 432 short records refused. No PCIe or network.");
#ifdef ORCHARD_SESSION
    puts("Reorder timer: queued records delivered exactly once even with no new RX data.");
#else
    puts("Reference: quiet RX ring stranded deferred records until explicit drain.");
#endif
#ifdef ORCHARD_CHANNEL
    channelChecks();
    metadata=true;
    for (unsigned policy=0;policy<3;++policy) for (unsigned mode=0;mode<16;++mode) {
        mixed=policy==2;
        legacy=mode&1;
        checkHost(confirm(mode&2 ? 2 : 1,mode&4 ? 6 : 36,policy!=0,mode&2,mode&8,Change::none));
    }
    checkHost(openLinks==40 && secureLinks==80);
    puts("Metadata only: 48 more handoffs across both scan formats and both bands, with or without HT.");
    metadata=false;
#endif
    for (auto mode=0;mode<8;++mode) {
        mixed=mode&1;
        const unsigned channel=mode&2 ? 36 : 6;
        reconnect(true,true,mode&4,channel);
        reconnect(true,false,mode&4,channel);
        reconnect(false,true,mode&4,channel);
        reconnect(false,false,mode&4,channel);
    }
    puts("Warm station: 32 second joins with disconnect before or after completion. Simulated.");
#ifdef ORCHARD_SESSION
    partial=true;
    const Change changed[]={Change::none,Change::security,Change::moved};
    for (unsigned mode=0;mode<16;++mode) {
        mixed=mode&8;
        for (const auto fault:changed) {
            const auto ok=confirm(mode&2 ? 200 : 1,mode&4 ? 36 : 6,mode&1,mode&2,mode&8,fault);
            checkHost(ok==(fault==Change::none));
        }
    }
    puts("Menu retained after partial sweep: 16 fresh links, 32 changed peers rejected. Simulated.");
#ifdef ORCHARD_RECOVERY
    const FailedAssociation cases[]={
        {0xffff,6,0xffff,Outcome::internalAssociation},
        {0xfffe,13,0xffff,Outcome::unhandledAuthentication},
        {0xfffd,17,0xffff,Outcome::refusedAuthentication},
        {0xfffc,1,0xffff,Outcome::associationTimeout},
        {0xfffc,2,0xffff,Outcome::authenticationTimeout},
        {0xfffb,1,0xffff,Outcome::internalAuthentication},
        {0x431,17,0,Outcome::rejected},
        {0xfffc,3,0xffff,Outcome::unknown},
        {0xfffd,13,0,Outcome::unknown},
        {0x431,2048,0,Outcome::unknown},
    };
    partial=false;
    const unsigned bands[]={6,36};
    for (const auto &row:cases) {
        failure=&row;
        for (unsigned channel:bands) checkHost(!confirm(1,channel,true,false,true,Change::none));
    }
    failure=nullptr;
    puts("Recovery: passive single-channel confirmations, 20 vendor association failures, no false link.");
#ifdef ORCHARD_HOTSPOT_TEST
    mixed=false;
    hotspot=true;
    for (unsigned mode=0;mode<16;++mode) {
        partial=mode&1;
        for (auto fault:changed) {
            const auto ok=confirm(2,mode&2 ? 36 : 6,true,mode&4,mode&8,fault);
            checkHost(ok==(fault==Change::none));
        }
    }
    puts("Hotspot: 16 simulated WPA2 links on dual advertisements, 32 changed confirmations rejected.");
#endif
#endif
#endif
#endif
#endif
#else
    checkHost(mismatches==528);
    puts("Binding-7: 48 matching and 528 changed selections reached simulated BSS_START.");
#endif
}
