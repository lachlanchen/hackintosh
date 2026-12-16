// SPDX-License-Identifier: GPL-2.0-only
// Exercise the production gate and ticket without a sensor, mapper or IOKit.
#include "InfraredPreview.hpp"
#include "radio_mapper_fixture.hpp"
#include <cstdio>
#include <map>
#include <string>

using IOReturn=int;
enum { kIOReturnBusy=1,kIOReturnNotReady,kIOReturnNoMemory };
static bool IOLockTryLock(bool *busy) {
    if (*busy) return false;
    *busy=true;
    return true;
}
static void IOLockUnlock(bool *busy) { assert(*busy); *busy=false; }

namespace orchard::cio2 {
enum class Result { passed };
static Result checkMaps(IOPCIDevice &,IOService &,uint64_t &) {
    assert(false); // No new mapping, not even on error.
    return Result::passed;
}
}
namespace orchard::fusion {
static bool released=true;
static bool gpuReleased() { return released; }
#ifdef ORCHARD_STATION_VIDEO
struct StationVideo {
    bool acquired=false,ok=true,down=false;
    bool acquire() { assert(!acquired); return acquired=ok; }
    bool current() const { return acquired && !down; }
    void drop() { acquired=false; }
};
#endif
template<class T> bool number(T &s,const char *key,uint64_t n) {
    return s.getProperty(key) && s.deadline==n;
}
template<class T> bool same(T &s,const char *key,const char *value) {
    return s.text.at(key)==value;
}
}

struct Gate : IOService {
    IOPCIDevice pci;
    bool busy=false,*lock=&busy,client=false,offline=false,sleeping=false,streamOwner=false;
    struct {
        bool pci=false;
        struct { bool master=false,quarantine=false,mapping=false; } dev;
#ifdef ORCHARD_STATION_VIDEO
        const orchard::fusion::StationVideo *station=nullptr;
#endif
    } live;
    bool indicatorUsed=true,infraredUsed=true,indicatorCycled=false,patternReady=false,previewPending=true;
    bool staleDeadline=false,staleState=false,interrupt=false,failPublish=false;
    uint64_t now=0,deadline=0;
    orchard::infrared::Preview preview;
    std::map<std::string,std::string> text{
        {"OrchardCameraMapState","host-checked-and-released"},
        {"InfraredLightStatus","white indicator GPIO cycled"},
        {"InfraredIDStatus","OV7251 standby; SC_REG5 zero"},
        {"InfraredPatternStatus","OV7251 vertical bars verified"},
        {"InfraredPreviewStatus","armed"}
    };
    Gate(uint64_t arm=42) {
        provider=&pci;
        checked=true;
        assert(preview.pattern(40) && preview.arm(arm));
        now=deadline=preview.deadline();
    }
    bool isOpen() const { return client; }
    uint64_t oc_now_us() const { assert(busy); return now; }
    bool getProperty(const char *key) const {
        assert(!std::strcmp(key,"InfraredPreviewDeadlineUS"));
        return deadline!=0;
    }
    bool setProperty(const char *key,const char *value) {
        assert(busy && offline && !std::strcmp(key,"OrchardCameraMapState"));
        if (failPublish) return false;
        text.at(key)=value;
        return true;
    }
    void cancelPattern() {
        assert(busy && offline);
        preview.cancel();
        if (!staleDeadline) deadline=0;
        if (previewPending && !staleState) text.at("InfraredPreviewStatus")="expired";
        previewPending=false;
        if (interrupt) expireMaps();
    }
    ~Gate() override { assert(!pci.opens && !pci.enable && !pci.memoryWrites); }
    #include "../camera/mapper/CameraGate.inc"
};

int main() {
#ifdef ORCHARD_STATION_VIDEO
    for (unsigned fault=0;fault<24;++fault) {
        Gate c;
        assert(c.resumeColor()==kIOReturnNotReady);
        assert(c.mapRequest(true)==0 && !c.videoPermitted());
        switch (fault) {
            case 0:break;
            case 1:c.client=true; break;
            case 2:c.busy=true; break;
            case 3:c.sleeping=true; break;
            case 4:c.expireMaps(); break;
            case 5:c.live.dev.master=true; break;
            case 6:c.live.dev.mapping=true; break;
            case 7:c.live.dev.quarantine=true; break;
            case 8:c.pci.client=&c; break;
            case 9:c.pci.active=false; break;
            case 10:c.streamOwner=true; break;
            case 11:c.live.pci=true; break;
            case 12:c.checked=false; break;
            case 13:c.previewPending=true; break;
            case 14:c.patternReady=true; break;
            case 15:c.deadline=4; break;
            case 16:c.active=false; break;
            case 17:orchard::fusion::released=false; break;
            case 18:c.stationVideo.ok=false; break;
            case 19:c.stationVideo.down=true; break;
            case 20:c.failPublish=true; break;
            case 21:c.sealedForStation=false; break;
            case 22:c.text["OrchardCameraMapState"]="expired"; break;
            case 23:c.provider=nullptr; break;
        }
        assert((c.resumeColor()==0)==(fault==0));
        assert(c.offline && c.videoPermitted()==!fault && c.busy==(fault==2));
        if (!fault) {
            assert(c.text.at("OrchardCameraMapState")=="rgb-ready");
            assert(c.resumeColor()!=0 && c.mapRequest(false)!=0 && c.mapRequest(true)!=0);
            assert(!c.previewPending && !c.preview.deadline());
            c.stationVideo.down=true;
            assert(!c.videoPermitted());
        } else assert(!c.live.station && !c.stationVideo.acquired);
        orchard::fusion::released=true;
    }
    std::puts("Station video: one sealed handoff, 23 refusals, radio loss and no repeat.");
#endif
    for (uint64_t arm:{42u,30000040u,60000039u}) {
        Gate c(arm);
        const auto limit=c.deadline;
        c.now=limit-1;
        assert(c.mapRequest(true)==kIOReturnNotReady && !c.busy && !c.offline);
        assert(c.preview.deadline()==limit && c.previewPending);
        c.now=limit;
#ifdef ORCHARD_IR_EXPIRED_SEAL
        assert(c.mapRequest(true)==0 && c.offline && !c.busy);
        assert(!c.deadline && !c.previewPending && !c.preview.deadline());
        assert(c.text.at("InfraredPreviewStatus")=="expired" && c.text.at("OrchardCameraMapState")=="sealed");
        assert(!c.preview.arm(limit+1) && !c.preview.take(limit-1));
#endif
        assert(c.mapRequest(true)==kIOReturnNotReady);
    }
    for (unsigned stage=0;stage<4;++stage) {
        Gate c;
        c.preview.cancel();
        c.deadline=0;
        c.previewPending=stage==1;
        if (!stage) c.indicatorUsed=c.infraredUsed=false;
        const char *states[]={"locked","tested","passive exposure stopped","shutdown not confirmed"};
        c.text.at("InfraredPreviewStatus")=states[stage];
        assert((c.mapRequest(true)==0)==(stage<3));
    }
    for (unsigned i=0;i<32;++i) {
        Gate c;
        switch (i) {
            case 0:c.client=true; break;
            case 1:c.busy=true; break;
            case 2:c.sleeping=true; break;
            case 3:c.expireMaps(); break;
            case 4:c.live.dev.master=true; break;
            case 5:c.live.dev.mapping=true; break;
            case 6:c.live.dev.quarantine=true; break;
            case 7:c.pci.client=&c; break;
            case 8:c.pci.active=false; break;
            case 9:c.streamOwner=true; break;
            case 10:c.live.pci=true; break;
            case 11:c.indicatorUsed=false; break;
            case 12:c.infraredUsed=false; break;
            case 13:c.patternReady=true; break;
            case 14:c.indicatorCycled=true; break;
            case 15:c.deadline=0; break;
            case 16:++c.deadline; break;
            case 17:c.previewPending=false; break;
            case 18:c.preview.cancel(); break;
            case 19:c.text.at("InfraredLightStatus")="idle"; break;
            case 20:c.text.at("InfraredIDStatus")="idle"; break;
            case 21:c.text.at("InfraredPatternStatus")="failed"; break;
            case 22:c.text.at("InfraredPreviewStatus")="tested"; break;
            case 23:c.now=UINT64_MAX; break;
            case 24:c.now=0; break;
            case 25:c.active=false; break;
            case 26:orchard::fusion::released=false; break;
            case 27:c.staleState=true; break;
            case 28:c.staleDeadline=true; break;
            case 29:c.interrupt=true; break;
            case 30:c.failPublish=true; break;
            case 31:c.checked=false; break;
        }
        const auto status=c.mapRequest(true);
#ifndef ORCHARD_IR_EXPIRED_SEAL
        // Old gate checks "tested" without consulting the ticket. This
        // synthetic contradiction is refused by the expiry-aware build.
        if (i==22) { assert(status==0); continue; }
#endif
        assert(status!=0 && c.text.at("OrchardCameraMapState")!="sealed");
        assert(c.busy==(i==1));
        orchard::fusion::released=true;
    }
#ifdef ORCHARD_IR_EXPIRED_SEAL
    std::puts("Expired IR seal: 3 deadlines, 4 ordinary outcomes and 32 refusals. No I/O.");
#else
    std::puts("Original IR seal: expired armed ticket stays blocked. No I/O.");
#endif
}
