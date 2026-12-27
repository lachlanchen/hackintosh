// SPDX-License-Identifier: GPL-2.0-only
// No IOKit access. Exercise the production startup latch and first-open checks.
#include "../radio/fusion/IndependentBoot.hpp"
#include <atomic>
#include <cassert>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <thread>
#include <vector>

using Boot=orchard::radio::IndependentBoot;

static void startup() {
    for (unsigned scenario=0;scenario<8;++scenario) {
        Boot boot;
        unsigned ticks=0,reads=0;
        const auto live=[&] { return scenario!=4 || ticks<5; };
        const bool ready=boot.waitForAC(live,[&] {
            ++reads;
            if (scenario==6 && ticks==1) boot.stop();
            switch (scenario) {
                case 0: return true;
                case 1: return ticks>=84;
                case 2: return ticks>=119;
                case 3: return ticks==120;
                case 5: return ticks==0 || ticks>=2;
                case 6: return true;
                default: return false;
            }
        },[&] { ++ticks; });
        const unsigned expected[]={1,85,120,120,5,3,1,120};
        assert(ticks==expected[scenario] && reads==ticks+(scenario!=4));
        assert(ready==(scenario<=2 || scenario==5));
        assert(boot.state()==(scenario==6 ? Boot::stopped : Boot::idle));
    }
    for (unsigned fault=0;fault<10;++fault) {
        Boot boot;
        unsigned probes=0,maps=0,claims=0;
        if (fault==1) boot.stop();
        auto current=[&] {
            ++probes;
            if ((fault==2 && probes==1) || (fault==3 && probes==2)) boot.stop();
            return fault!=4 && (fault!=5 || probes!=2);
        };
        auto map=[&] {
            ++maps;
            if (fault==6) boot.stop();
            return fault!=7;
        };
        auto attach=[&] {
            ++claims;
            if (fault==8) boot.stop();
            return fault!=9;
        };
        assert(boot.start(current,map,attach)==(fault==0));
        assert(!boot.waitForAC([]{return true;},[]{assert(false);return true;},[]{}));
        assert(!boot.start(current,map,attach));
        assert(maps==(fault==0 || fault==3 || fault>=5));
        assert(claims==(fault==0 || fault>=8));
        assert(boot.state()==(!fault ? Boot::matched :
            (fault<=3 || fault==6 || fault==8) ? Boot::stopped : Boot::failed));
        boot.stop();
        assert(boot.state()==Boot::stopped && !boot.start(current,map,attach));
    }
    for (bool cancel:{false,true}) {
        Boot boot;
        std::atomic<unsigned> maps{0},matches{0},starts{0};
        std::atomic<bool> run{false};
        std::vector<std::thread> clients;
        for (unsigned i=0;i<12;++i)
            clients.emplace_back([&] {
                while (!run.load()) std::this_thread::yield();
                if (boot.start([]{return true;},[&]{++maps;return true;},[&]{++matches;return true;}))
                    ++starts;
            });
        run=true;
        if (cancel) boot.stop();
        for (auto &thread:clients) thread.join();
        assert(starts<=matches && matches<=maps && maps<=1);
        assert(cancel ? boot.state()==Boot::stopped : starts==1 && boot.state()==Boot::matched);
    }
}

#define ORCHARD_INDEPENDENT_VIDEO 1
#define ORCHARD_STATION_VIDEO 1
#define ORCHARD_CAMERA_MAPS 1
#include "radio_mapper_fixture.hpp"

namespace orchard::cio2 {
enum class Result { passed, failed };
static unsigned requests=0, fault=0;
static Result checkMaps(IOPCIDevice &pci,IOService &owner,uint64_t &generation) {
    assert(pci.isOpen(&owner) && !(pci.command&4));
    ++requests;
    if (fault==3) generation=0;
    if (fault==4) owner.active=false;
    if (fault==5) owner.provider=nullptr;
    return fault==2 ? Result::failed : Result::passed;
}
}

struct Color : IOService {
    IOPCIDevice device;
    bool offline=true,sleeping=false,streamOwner=false,patternReady=false,previewPending=false;
    struct {
        bool pci=false,station=false;
        struct { bool master=false,mapping=false,quarantine=false; } dev;
    } live;
    struct { uint64_t deadline() const { return 0; } } preview;
    bool published=false,blocked=false;
#ifdef ORCHARD_INDEPENDENT_IR
    using IOReturn=int;
    enum { kIOReturnNotReady=78 };
    bool opened=false,indicatorUsed=false,indicatorCycled=false,infraredUsed=false,cancelled=false;
    bool isOpen() const { return opened; }
    void cancelPattern() { cancelled=true; previewPending=patternReady=indicatorCycled=false; }
#endif
    Color() { provider=&device; device.requested=false; }
    bool getProperty(const char *key) {
        assert(!std::strcmp(key,"InfraredPreviewDeadlineUS"));
        return false;
    }
    bool setProperty(const char *key,const char *value) {
        assert(!std::strcmp(key,"OrchardCameraMapState"));
        if (!std::strcmp(value,"blocked")) return blocked=true;
        assert(!std::strcmp(value,"rgb-ready") && !published);
        published=orchard::cio2::fault!=1;
        return published;
    }
    #include "../camera/mapper/CameraGate.inc"
};

#ifdef ORCHARD_INDEPENDENT_IR
static void passive() {
    using namespace orchard::cio2;
    fault=0;
    for (unsigned i=0;i<14;++i) {
        requests=0;
        Color c;
        assert(!c.infraredReady() && !requests);
        if (i==1) c.opened=true;
        if (i==2) c.indicatorUsed=true;
        if (i==3) c.infraredUsed=true;
        if (i==4) c.previewPending=true;
        if (i==5) c.infraredInterlock()=true;
        if (i && i<=5) {
            assert(!c.preparePassive() && !requests && !c.infraredReady());
            continue;
        }
        if (i==6) assert(c.prepareColor());
        assert(c.preparePassive() && c.infraredReady() && c.offline);
        c.indicatorUsed=true;
        assert(!c.preparePassive() && requests==1);
        assert(!c.recentIndicator(100));
        c.pulseAt=100;
        assert(!c.recentIndicator(100));
        c.indicatorCycled=true;
        assert(!c.recentIndicator(99) && c.recentIndicator(100) && c.recentIndicator(60000099));
        assert(!c.recentIndicator(60000100) && !c.recentIndicator(UINT64_MAX));
        c.indicatorCycled=false;
        c.previewPending=true;
        if (i==7) c.infraredInterlock()=true;
        if (i==8) c.expireMaps();
        if (i==9) c.sleeping=true;
        if (i==10) c.live.dev.master=true;
        if (i==11) c.device.command=4;
        if (i==12) c.device.active=false;
        if (i==13) c.live.dev.quarantine=true;
        if (i>=7) {
            assert(c.endInfrared(0)==Color::kIOReturnNotReady);
            assert(c.blocked && c.cancelled && !c.previewPending && !c.videoPermitted());
            assert(!c.prepareColor() && !c.infraredReady());
        } else {
            assert(c.endInfrared(42)==42 && !c.blocked && !c.cancelled);
            assert(c.endInfrared(0)==0 && c.offline && c.videoPermitted());
            c.previewPending=false;
            assert(c.prepareColor() && requests==1);
        }
    }
    puts("Passive IR: 14 first-open, RGB handoff, ownership and shutdown cases passed.");
}
#endif

int main() {
    startup();
#ifdef ORCHARD_INDEPENDENT_IR
    passive();
#endif
    using namespace orchard::cio2;
    for (fault=0; fault<18; ++fault) {
        requests=0;
        Color c;
        switch (fault) {
            case 6:c.device.onOpen=1; break;
            case 7:c.device.onOpen=3; break;
            case 8:c.device.onClose=4; break;
            case 9:c.device.onClose=5; break;
            case 10:c.device.command=4; break;
            case 11:c.sleeping=true; break;
            case 12:c.live.dev.quarantine=true; break;
            case 13:c.live.station=true; break;
            case 14:c.previewPending=true; break;
            case 15:c.patternReady=true; break;
            case 16:c.offline=false; break;
            case 17:c.expireMaps(); break;
        }
        assert(!c.videoPermitted());
        assert(c.prepareColor()==(fault==0));
        assert(c.prepareColor()==(fault==0));
        assert(c.videoPermitted()==(fault==0));
        assert(c.published==(fault==0) && c.blocked==(fault>0 && fault<11));
        assert(requests<=1 && (fault || requests==1));
        assert(!c.device.isOpen() && !c.device.memoryWrites && !c.device.enable);
        c.expireMaps();
        assert(!c.videoPermitted() && !c.prepareColor());
    }
    puts("Independent startup: concurrent requests, cancellation and 18 first-open cases passed.");
}
