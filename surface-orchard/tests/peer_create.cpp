// SPDX-License-Identifier: GPL-2.0-only
#ifdef KERNEL
#include "NativeApple.hpp"
#include "IO80211AWDLProtocol.h"
#include <net/kpi_interface.h>
#else
#include <cassert>
#include <cstring>
#include <cstdio>
#include <cstdint>
// These stand-ins are for registration only. The timing fixture has
// a different abstract family and must not share their constructors.
namespace {
using IOReturn=int;
enum { kIOReturnSuccess=0, kIOReturnBadArgument=1, kIOReturnNotReady=2,
       kIOReturnUnsupported=3, APPLE80211_VIF_AWDL=6 };
struct __attribute__((packed)) apple80211_virt_if_create_data {
    uint32_t version;
    uint8_t mac[6];
    uint16_t unk1;
    uint32_t role;
    uint8_t bsd_name[16];
};
struct IO80211InfraProtocol {
    virtual IOReturn setVIRTUAL_IF_CREATE(apple80211_virt_if_create_data *)=0;
};
struct IO80211Controller {
    bool offline=false,busy=false;
    bool isInactive() const { return offline; }
    bool isCommandProhibited(int selector) const { assert(!selector); return busy; }
};
struct Network {
    const char *prefix;
    uint32_t index,unit;
    uint8_t mac[6]{};
    unsigned size=6;
    bool unavailable=false;
    Network **withdraw=nullptr;
};
static const char *ifnet_name(Network *n) { return n->prefix; }
static uint32_t ifnet_unit(Network *n) { return n->unit; }
static uint32_t ifnet_index(Network *n) { return n->index; }
static unsigned ifnet_addrlen(Network *n) { return n->size; }
static int ifnet_lladdr_copy_bytes(Network *n,void *dst,unsigned len) {
    assert(len==6);
    if (n->unavailable) return -1;
    if (n->withdraw) *n->withdraw=nullptr;
    std::memcpy(dst,n->mac,len);
    return 0;
}
struct IO80211SkywalkInterface {
    IO80211Controller *owner=nullptr;
    Network *network=nullptr;
    bool inactive=false;
    unsigned role=1;
    uint64_t id=17;
    bool isInactive() const { return inactive; }
    IO80211Controller *getController() const { return owner; }
    unsigned getInterfaceRole() const { return role; }
    Network *getBSDInterface() const { return network; }
    uint64_t getRegistryEntryID() const { return id; }
};
struct IO80211AWDLProtocol : IO80211SkywalkInterface {
    const char *name="awdl7";
    const char *getBSDName() const { return name; }
};
}
#endif
#include "PeerBSD.hpp"

// Exercise the actual IO80211 method signature, with no constructors,
// kext personality or BSD registration in the kernel build.
class PeerFactory : public IO80211InfraProtocol {
public:
    struct Hold { bool owned; };
    IO80211Controller *card=nullptr;
    IO80211SkywalkInterface *sta=nullptr;
    IO80211AWDLProtocol *peer=nullptr;
    apple80211_virt_if_create_data *span=nullptr;
    orchard_peer_registration first{},next{};
    unsigned count=0,read=0,held=0,committed=0,cancelled=0,fault=0;
    bool writable(const void *data,unsigned size) const {
        return count==size && data==span && !(fault==1 && read==2);
    }
    bool snapshot(orchard_peer_registration &out) {
        out=read++ ? next : first;
        if (fault==2 && read==2) span->mac[3]^=1;
        return fault!=3 && !(fault==4 && read==2);
    }
    bool acquire(const orchard_peer_registration &,Hold &hold) {
        if (held || fault==5) return false;
        ++held;
        hold.owned=true;
        return true;
    }
    bool inspect(const Hold &hold,orchard::wifi::PeerPortReport &out) const {
        return hold.owned && orchard::wifi::inspectPeer(card,sta,peer,out);
    }
    bool review(Hold &hold,const orchard_peer_registration &) {
        assert(held && hold.owned);
        if (fault==7) span->role=0;
        if (fault==8) count=0;
        return fault!=9;
    }
    bool commit(Hold &hold) {
        if (!held || !hold.owned || fault==6) return false;
        hold.owned=false;
        --held;
        ++committed;
        return true;
    }
    void cancel(Hold &hold) {
        if (held && hold.owned) {
            hold.owned=false;
            --held;
            ++cancelled;
        }
    }
    IOReturn setVIRTUAL_IF_CREATE(apple80211_virt_if_create_data *data) override {
        return orchard::wifi::createPeer(*this,data);
    }
};

#ifdef KERNEL
static_assert(__is_abstract(PeerFactory));
#else
namespace {
struct Hardware {
    IO80211Controller card;
    Network primary{"en",1,5},secondary{"awdl",3,7};
    IO80211SkywalkInterface sta;
    IO80211AWDLProtocol peer;
    PeerFactory factory;
    apple80211_virt_if_create_data request{};
    explicit Hardware(const orchard_peer_registration &r) {
        sta.owner=peer.owner=&card;
        sta.network=&primary;
        peer.network=&secondary;
        peer.role=6;
        peer.id=19;
        request.version=1;
        request.role=6;
        std::memcpy(primary.mac,r.local[0],6);
        std::memcpy(secondary.mac,r.local[1],6);
        std::memcpy(request.mac,r.local[1],6);
        factory.card=&card;
        factory.sta=&sta;
        factory.peer=&peer;
        factory.span=&request;
        factory.count=sizeof(request);
        factory.first=factory.next=r;
    }
    void run(const char *expected=nullptr) {
        const auto prior=request;
        IO80211InfraProtocol &infra=factory;
        int rc=infra.setVIRTUAL_IF_CREATE(&request);
        assert(!factory.held && factory.cancelled<=1);
        assert(factory.committed==unsigned(expected!=nullptr));
        if (expected) {
            assert(rc==kIOReturnSuccess && !factory.cancelled && factory.read==2);
            assert(!std::memcmp(&prior,&request,16));
            assert(!std::strcmp(reinterpret_cast<char *>(request.bsd_name),expected));
        } else {
            assert(rc!=kIOReturnSuccess && !std::memcmp(prior.bsd_name,request.bsd_name,16));
            if (factory.read==2) assert(factory.cancelled==1);
        }
    }
};
}

extern "C" void peer_create_cases(const orchard_peer_registration *record) {
    assert(orchard_registration_valid(record));
    {
        Hardware h(*record);
        h.run("awdl7");
        Hardware zero(*record);
        zero.secondary.unit=0;
        zero.peer.name="awdl0";
        zero.run("awdl0");
    }
    for (unsigned i=0;i<32;++i) {
        Hardware h(*record);
        reinterpret_cast<unsigned char *>(&h.request)[i]^=1;
        h.run();
        assert(!h.factory.cancelled);
    }
    for (unsigned i=0;i<42;++i) {
        Hardware h(*record);
        switch (i) {
        case 0: h.card.offline=true; break;
        case 1: h.card.busy=true; break;
        case 2: h.sta.inactive=true; break;
        case 3: h.peer.inactive=true; break;
        case 4: h.peer.owner=nullptr; break;
        case 5: h.sta.owner=nullptr; break;
        case 6: h.sta.role=6; break;
        case 7: h.peer.role=1; break;
        case 8: h.sta.network=nullptr; break;
        case 9: h.peer.network=nullptr; break;
        case 10: h.peer.network=&h.primary; break;
        case 11: h.primary.prefix="awdl"; break;
        case 12: h.secondary.prefix="en"; break;
        case 13: h.primary.size=4; break;
        case 14: h.secondary.size=5; break;
        case 15: h.primary.index=h.secondary.index; break;
        case 16: h.secondary.index=0; break;
        case 17: h.primary.mac[1]^=1; break;
        case 18: h.secondary.mac[1]^=1; break;
        case 19: h.secondary.unit=6; break;
        case 20: h.peer.id=h.sta.id; break;
        case 21: h.primary.unavailable=true; break;
        case 22: h.secondary.unavailable=true; break;
        case 23: h.peer.name="awdl07"; break;
        case 24: h.peer.name=nullptr; break;
        case 25: h.primary.withdraw=&h.peer.network; break;
        case 26: h.secondary.withdraw=&h.sta.network; break;
        case 27: ++h.factory.next.epoch[0]; break;
        case 28: ++h.factory.next.epoch[1]; break;
        case 29: ++h.factory.next.association; break;
        case 30: ++h.factory.next.probe; break;
        case 31: ++h.factory.next.channel; break;
        case 32: ++h.factory.next.bssid[1]; break;
        case 33: ++h.factory.next.local[1][1]; break;
        case 34: ++h.factory.next.adapter; break;
        case 35: --h.factory.next.sampled_ns; break;
        case 36: h.factory.next.sampled_ns=record->requested_ns+100000000; break;
        case 37: h.factory.next.association=0; break;
        case 38: h.factory.next.local[0][0]|=1; break;
        case 39: h.factory.next.bssid[0]|=1; break;
        case 40: h.factory.next.requested_ns=0; break;
        case 41: h.factory.next.channel=0; break;
        }
        h.run();
        assert(h.factory.cancelled==1);
    }
    for (unsigned i=1;i<=9;++i) {
        Hardware h(*record);
        h.factory.fault=i;
        h.run();
        assert(h.factory.cancelled==(i!=3 && i!=5));
    }
    for (unsigned n=0;n<65;++n) {
        if (n==sizeof(apple80211_virt_if_create_data)) continue;
        Hardware h(*record);
        h.factory.count=n;
        h.run();
        assert(!h.factory.read && !h.factory.cancelled);
    }
    std::puts("Peer interface: 2 observed BSD names and 147 refusals. No system interface.");
}
#endif
