// SPDX-License-Identifier: GPL-2.0-only
#include "StationVideo.hpp"
#include <cstdio>
using orchard::fusion::StationVideo;

namespace {
struct Test {
    IOPCIDevice pci;
    IOService card,other;
    IOMapper radio,receiver,system,replacement;
    OSString version{"device-v1"};
    OSData marker;
    OSIterator &it=IOService::iterator;
    StationVideo video;

    Test() {
        it.items[0]=&card;
        card.provider=&pci;
        card.parent=&pci;
        pci.client=&card;
        pci.serial=11;
        card.serial=12;
        receiver.serial=18;
        system.serial=19;
        IOMapper::gSystem=&system;
        for (auto *key:{"OrchardNativePort","OrchardNativeController","IOPCIUseDeviceMapper"})
            card.props[key]=kOSBooleanTrue;
        card.props["OrchardStationMapper"]=&version;
        for (auto *key:{"orchard,fusion","orchard,station-mapped","orchard,native-wifi-ready"})
            pci.props[key]=&marker;
        pci.props["iommu-parent"]=&radio;
    }

    ~Test() {
        video.drop();
        video.drop();
        assert(!video.acquire() && !video.current());
        assert(!it.refs && !IOService::lookup.refs && !yes.refs && !no.refs);
        IOService::match=IOService::found=it.valid=true;
        IOMapper::gSystem=nullptr;
        it.items[0]=it.items[1]=nullptr;
    }
    void mutate(unsigned n) {
        switch (n) {
        case 0: card.inactive=true; break;
        case 1: pci.inactive=true; break;
        case 2: radio.inactive=true; break;
        case 3: card.provider=&other; break;
        case 4: IOMapper::gSystem=&radio; break;
        case 5: card.props["OrchardNativePort"]=kOSBooleanFalse; break;
        case 6: card.props["OrchardStationStopped"]=kOSBooleanFalse; break;
        case 7: card.props["OrchardNoticeError"]=kOSBooleanTrue; break;
        case 8: pci.props["iommu-parent"]=&replacement; break;
        case 9: pci.client=&other; break;
        case 10: pci.client=nullptr; break;
        case 11: card.props.erase("OrchardNativeController"); break;
        case 12: card.props.erase("IOPCIUseDeviceMapper"); break;
        case 13: radio.size=8192; break;
        case 14: radio.serial=0; break;
        case 15: pci.afterCopy=[](IORegistryEntry &p,const char *key) {
            if (!strcmp(key,"iommu-parent"))
                static_cast<IOPCIDevice &>(p).client->props.erase("OrchardNativePort");
            }; break;
        case 16: IOMapper::gSystem=nullptr; break;
        case 17: pci.serial=0; break;
        case 18: card.serial=0; break;
        case 19: card.serial=pci.serial; break;
        case 20: radio.serial=card.serial; break;
        case 21: ++radio.serial; break;
        case 22: pci.serial+=2; break;
        case 23: ++card.serial; break;
        case 24: IOMapper::gSystem=&replacement; break;
        default: assert(false);
        }
    }
};
}

int main() {
#ifdef ORCHARD_DOMAIN_LEASE
    {
        Test t;
        t.radio.serial=t.receiver.serial=t.replacement.serial=0;
        assert(t.video.acquire() && !t.video.separate(t.radio) && t.video.separate(t.receiver));
        t.pci.props["iommu-parent"]=&t.replacement;
        assert(!t.video.current() && !t.video.separate(t.receiver));
    }
    {
        Test t;
        t.radio.serial=0;
        assert(t.video.acquire());
        ++t.radio.serial;
        assert(!t.video.current());
    }
#endif
    {
        Test t;
        assert(t.video.acquire() && !t.video.acquire() && t.video.current());
        assert(!t.video.separate(t.radio) && !t.video.separate(t.replacement));
        assert(t.video.separate(t.receiver));
        assert(t.card.refs==1 && t.pci.refs==1 && t.radio.refs==1);
    }
    {
        Test t;
        t.mutate(8);
        assert(t.video.acquire() && t.video.current());
        assert(t.replacement.refs==1 && !t.radio.refs);
    }
    for (unsigned i=0;i<25;++i) {
        Test t;
        assert(t.video.acquire());
        t.mutate(i);
        if (t.video.current()) std::fprintf(stderr,"Retained station accepted change %u\n",i);
        assert(!t.video.current() && !t.video.separate(t.receiver));
    }
    for (unsigned i=0;i<36;++i) {
#ifdef ORCHARD_DOMAIN_LEASE
        if (i==14) continue; // Private, held mapper is covered above.
#endif
        Test t;
        switch (i) {
        case 8: t.pci.props.erase("iommu-parent"); break;
        case 21: t.it.valid=false; break;
        case 22: t.it.items[1]=&t.other; break;
        case 23: t.it.items[0]=nullptr; break;
        case 24: IOService::found=false; break;
        case 25: IOService::match=false; break;
        case 26: t.card.parent=&t.other; break;
        case 27: t.pci.props["iommu-parent"]=&t.other; break;
        case 28: t.radio.vtd=false; break;
        case 29: t.pci.bus=2; break;
        case 30: t.pci.slot=1; break;
        case 31: t.pci.function=1; break;
        case 32: t.marker.byte=0; break;
        case 33: t.version.text="stale"; break;
        case 34: t.pci.props.erase("orchard,fusion"); break;
        case 35: t.card.parent=nullptr; break;
        default: t.mutate(i);
        }
        const bool accepted=t.video.acquire();
        if (accepted) std::fprintf(stderr,"Station accepted invalid state %u\n",i);
        assert(!accepted && !t.video.current());
        assert(!t.card.refs && !t.pci.refs && !t.radio.refs && !t.other.refs);
    }
#ifdef ORCHARD_DOMAIN_LEASE
    std::puts("Station video: 35 refusals and 27 retained-state changes, including private domains.");
#else
    std::puts("Station video: 36 attachment refusals and 25 retained-state changes; references balanced.");
#endif
}
