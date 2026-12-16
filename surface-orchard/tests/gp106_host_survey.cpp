// SPDX-License-Identifier: MIT
#include "gp106_dma_fixture.hpp"
#include "../gpu/gp106/HostSurvey.hpp"
#include <cstdio>
#include <initializer_list>

using fixture::bus;
using fixture::Mapping;
using orchard::pascal::copy::HostSurvey;

namespace {
struct Life {
    unsigned calls=0,limit=0;
    Mapping *change=nullptr;
    int page=-1;
};
bool current(void *arg) {
    auto &x=*static_cast<Life *>(arg);
    ++x.calls;
    if (x.calls==8 && x.change) x.change->movePage=x.page;
    if (x.calls==10) assert(!bus.commands && !bus.controls.commands);
    return x.calls!=x.limit;
}
unsigned checks=0;
void run(const char *stage,Life x={},unsigned size=4096) {
    ++checks;
    IOMapper mapper;
    mapper.page=size;
    const auto r=HostSurvey::exercise(mapper,current,&x);
    const bool ok=!stage;
    assert(!std::strcmp(r.stage,ok ? "twelve-direct-and-released" : stage));
    assert(ok==r.released());
    assert((r.cleanup!=kIOReturnSuccess)==(!ok && !std::strcmp(stage,"release-unconfirmed")));
    if (ok) assert(x.calls==10 && bus.walks==3 && bus.controls.walks==3 &&
                   bus.controls.writes==1 && bus.writes==1 && bus.controls.reads==1 && bus.reads==1);
    for (auto p:{static_cast<Mapping *>(&bus),&bus.controls}) {
        assert(!p->bytes && !p->commands && !p->allocations && !p->shadow &&
               p->detaches==p->releases && p->releases<=1);
        if (ok) assert(p->releases==1);
    }
    bus={};
}
}

int main() {
    run(nullptr);
    run("control-map",{},16384);
    for (unsigned i=1;i<=10;++i) run("lease-lost",{0,i});
    for (unsigned k=0;k<2;++k) {
        Mapping &m=k ? bus.controls : static_cast<Mapping &>(bus);
        auto map=k ? "control-map" : "payload-map";
        auto alloc=k ? "control-map" : "payload-allocate";
        auto check=k ? "control-map" : "initial-translation";
        m.failBuffer=true; run(alloc);
        m.failCommand=true; run(alloc);
        m.failAttach=true; run(map);
        m.buffered=true; run(check);
        m.failWrite=1; run(k ? map : "synchronization");
        m.failRead=1; run("synchronization");
        m.failComplete=true; run("release-unconfirmed");
        m.failDetach=true; run("release-unconfirmed");
        m.first=1ull<<40; run(map);
        const int pages=k ? 3 : 9;
        for (int i=0;i<pages;++i) {
            m.badSegment=i; run(map);
            m.badCpu=i; run(check);
            m.shortPage=i; run(check);
            m.splitPage=i; run(map);
            m.shiftSegment=i; run("initial-translation");
            run("final-translation",{0,0,&m,i});
            m.changeRead=1; m.changeOffset=i*4096+4095; run("storage-changed");
            if (i) {
                m.sameHost=i; run(map);
                m.duplicateSegment=i; run(map);
            }
        }
    }
    bus.physical=bus.controls.cpuPage(0); run("payload-map");
    bus.first=bus.controls.first; run("payload-map");
    bus.failAttach=bus.controls.failComplete=true; run("release-unconfirmed");
    bus.failComplete=bus.controls.failDetach=true; run("release-unconfirmed");
    run(nullptr);
    std::printf("GTX host survey: %u cases, 12 distinct pages, 10 lifetime edges, no card.\n",checks);
}
