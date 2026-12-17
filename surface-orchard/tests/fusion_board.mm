// SPDX-License-Identifier: GPL-2.0-only
#define ORCHARD_CAPACITY_ONLY
#define ORCHARD_INVENTORY_ONLY
#define ORCHARD_BOARD_WINDOW
#include "../fusion/GpuHandoff.h"
#include "TrialPeers.hpp"
#include <memory>
#include <vector>

static QualificationReport compareReport(NSDictionary *d) {
    const auto state=report(d);
    const bool done=gpuFinished(state);
    IOPCIDevice device;
    IOService g;
    OSData mark;
    OSObject invalid;
    std::vector<std::unique_ptr<OSObject>> storage;
    g.provider=&device;
    g.parent=&device;
    device.props["orchard,gp106-board-trial"]=&mark;
#ifdef ORCHARD_PMU_WINDOW
    OSString bdf("2:0:0"),other("1:0:0");
    device.props["pcidebug"]=&bdf;
    const char *tags[]={"manual","memory","path","drain","lease","host","sizing","pmu"
#ifdef ORCHARD_BOARD_AUDIT
                       ,"audit"
#endif
    };
    for (auto tag:tags) device.props[std::string("orchard,gp106-")+tag+"-trial"]=&mark;
#endif
    for (NSString *field in d) {
        id item=d[field];
        OSObject *prop=&invalid;
        if ([item isKindOfClass:NSString.class]) {
            storage.emplace_back(new OSString([item UTF8String]));
            prop=storage.back().get();
        } else if ([item isKindOfClass:NSNumber.class]) {
            auto n=(__bridge CFNumberRef)item;
            if (CFGetTypeID(n)==CFBooleanGetTypeID())
                prop=[item boolValue] ? kOSBooleanTrue : kOSBooleanFalse;
            else if (!CFNumberIsFloatType(n)) {
                storage.emplace_back(new OSNumber([item unsignedLongLongValue]));
                prop=storage.back().get();
            }
        }
        g.props[field.UTF8String]=prop;
    }
    auto &it=IOService::iterator;
    it.items[0]=&g;
    using orchard::fusion::gpuReleased;
    assert(gpuReleased()==done);
    if (done) {
#ifdef ORCHARD_PMU_WINDOW
        for (auto tag:tags) {
            auto &entry=device.props[std::string("orchard,gp106-")+tag+"-trial"];
            entry=nullptr;
            assert(!gpuReleased());
            entry=&invalid;
            assert(!gpuReleased());
            entry=&mark;
        }
        device.props["pcidebug"]=&other;
        assert(!gpuReleased());
        device.props["pcidebug"]=&bdf;
        for (auto key:{"orchard,gp106-aperture-trial","orchard,gp106-id-trial"}) {
            device.props[key]=&mark;
            assert(!gpuReleased());
            device.props.erase(key);
        }
        device.afterCopy=[](IORegistryEntry &owner,const char *key) {
            if (!strcmp(key,"orchard,gp106-pmu-trial"))
                static_cast<IOService &>(owner).inactive=true;
        };
        assert(!gpuReleased() && device.inactive);
        device.afterCopy=nullptr;
        device.inactive=false;
        assert(gpuReleased());
#endif
        mark.byte=0;
        assert(!gpuReleased());
        mark.byte=1;
        device.client=&g;
        assert(!gpuReleased());
        device.client=nullptr;
        it.items[1]=&g;
        assert(!gpuReleased());
        it.items[1]=nullptr;
        it.valid=false;
        assert(!gpuReleased());
        it.valid=true;
        g.provider=nullptr;
        assert(!gpuReleased());
        g.provider=&device;
        device.inactive=true;
        assert(!gpuReleased());
        device.inactive=false;
        g.afterCopy=[](IORegistryEntry &owner,const char *key) {
            if (!strcmp(key,"OrchardTrainingMemoryState"))
                static_cast<IOService &>(owner).inactive=true;
        };
        assert(!gpuReleased() && g.inactive);
    }
    it.items[0]=nullptr;
    assert(!it.refs && !IOService::lookup.refs && !yes.refs && !no.refs);
    return state;
}

// Reuse the same cases, including the 17 x 17 copy-mask matrix.
#define report(dict) compareReport(dict)
#include "gp106_report.m"
