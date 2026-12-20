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

int main() {
    startup();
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
