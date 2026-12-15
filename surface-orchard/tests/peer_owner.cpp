// SPDX-License-Identifier: GPL-2.0-only
#ifdef KERNEL
#error "Host-only controller lifetime fixture"
#endif
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "PeerRegistration.h"
#include "PeerRequest.h"

using IOReturn=int;
enum { kIOReturnSuccess=0,kIOReturnNotReady=1,kIOReturnBadArgument=2,kIOReturnUnsupported=3,
       APPLE80211_VIF_AWDL=6,gIOServicePlane=1 };
struct apple80211_virt_if_create_data {
    uint32_t version;
    uint8_t mac[6];
    uint16_t unk1;
    uint32_t role;
    char bsd_name[16];
};
#include "PeerCreate.hpp"

static unsigned fault,blocks,allocated,objects;
static uint64_t now;
static unsigned worker,other;
using thread_t=unsigned *;
static thread_t executing=&worker;
static thread_t current_thread() { return executing; }
static uint64_t mach_continuous_time() { return now; }
static void absolutetime_to_nanoseconds(uint64_t t,uint64_t *n) { *n=t; }
static void *IOMalloc(size_t bytes) {
    assert(bytes==0x130);
    if (fault==6+(++allocated)) return nullptr;
    ++blocks;
    return std::malloc(bytes);
}
static void IOFree(void *ptr,size_t bytes) {
    assert(ptr && blocks && bytes==0x130); --blocks; std::free(ptr);
}
#define OSSafeReleaseNULL(p) do { if (p) (p)->release(); (p)=nullptr; } while (0)

struct TestService {
    unsigned refs=1;
    bool inactive=false;
    TestService() { ++objects; }
    virtual ~TestService() { assert(objects); --objects; }
    void retain() { assert(refs); ++refs; }
    void release() { assert(refs); if (!--refs) delete this; }
    bool isInactive() const { return inactive; }
};
struct IO80211WorkQueue {
    bool gate=true,thread=false;
    bool inGate() const { return gate; }
    bool onThread() const { return thread; }
};
struct IONetworkInterface: TestService {
    bool open=false,parent=false;
    bool isOpen() const { return open; }
    bool getParentEntry(int plane) const { assert(plane==gIOServicePlane); return parent; }
};
struct IONetworkController: TestService {
    IONetworkInterface *client=nullptr;
    unsigned terminations=0;
    virtual bool get(IONetworkInterface *&)=0;
    virtual void abortOffer()=0;
    bool attachInterface(IONetworkInterface **out,bool publish) {
        assert(!publish && !client && !*out);
        if (fault==12) return false;
        executing=&other;
        assert(get(*out) && !*out);
        executing=&worker;
        assert(get(*out) && *out);
        IONetworkInterface *again=nullptr;
        assert(get(again) && !again);
        if (fault==13) { OSSafeReleaseNULL(*out); return false; }
        client=*out;
        client->parent=true;
        if (fault==14) abortOffer();
        return true;
    }
    void detachInterface(IONetworkInterface *p,bool synchronous) {
        assert(!synchronous && !terminations && p==client);
        ++terminations;
    }
};
struct IO80211Controller: IONetworkController {
    IO80211WorkQueue work;
    bool prohibited=false;
    IO80211WorkQueue *getWorkQueue() { return &work; }
    bool isCommandProhibited(unsigned n) const { assert(!n); return prohibited; }
};
struct IO80211SkywalkInterface: TestService {
    IO80211Controller *controller=nullptr;
    bool bsd=true;
    unsigned role=1;
    auto getController() const { return controller; }
    auto getInterfaceRole() const { return role; }
    bool getBSDInterface() const { return bsd; }
};
struct Registration {
    struct RegistrationInfo { uint8_t bytes[0x130]; };
    RegistrationInfo *fRegistrationInfo=nullptr;
    ~Registration() { if (fRegistrationInfo) IOFree(fRegistrationInfo,sizeof(RegistrationInfo)); }
};
using IOSkywalkEthernetInterface=Registration;
using IOSkywalkNetworkInterface=Registration;
namespace MarvellW8897MlanHost { struct Context; }
struct OrchardPeerCallbacks {
    bool (*current)(IO80211Controller *,const orchard_peer_registration &);
    MarvellW8897MlanHost::Context *host=nullptr;
    bool (*reply)(MarvellW8897MlanHost::Context *,const orchard_peer_registration &,orchard_sync_key,
                  uint64_t &,orchard_sync_request *)=nullptr;
};
struct OrchardPeerInterface: IO80211SkywalkInterface {
    Registration first,second;
    Registration *mExpansionData=fault==5 ? nullptr : &first;
    Registration *mExpansionData2=fault==6 ? nullptr : &second;
    bool attached=false,defer=false,started=false,withdrawn=false;
    unsigned unit=8;
    orchard_peer_registration identity{};
    bool configure(IO80211Controller *c,const orchard_peer_registration &r,OrchardPeerCallbacks callbacks) {
        assert(c->work.gate && !controller && callbacks.host && callbacks.reply);
        identity=r;
        controller=c;
        role=6;
        bsd=false;
        return fault!=2;
    }
    bool attach(IO80211Controller *c) { assert(controller==c); return attached=(fault!=3); }
    bool initRegistrationInfo(Registration::RegistrationInfo *r,int version,unsigned size) {
        assert(attached && controller->work.gate && version==1 && size==sizeof(*r));
        r->bytes[0]=82;
        return fault!=4;
    }
    void deferBSDAttach(bool enabled) { assert(enabled); defer=true; }
    bool start(IO80211Controller *c) {
        assert(c==controller && defer && first.fRegistrationInfo!=second.fRegistrationInfo);
        assert(first.fRegistrationInfo->bytes[0]==82 && second.fRegistrationInfo->bytes[0]==82);
        return started=(fault!=9);
    }
    bool inspect(IO80211SkywalkInterface *station,orchard::wifi::PeerPortReport &r) {
        assert(controller->work.gate && started && attached && !withdrawn);
        if (!bsd || station->controller!=controller) return false;
        r.station=1; r.peer=2; r.stationIndex=9; r.peerIndex=10; r.unit=unit;
        memcpy(r.stationMac,identity.local[0],6);
        memcpy(r.peerMac,identity.local[1],6);
        snprintf(r.name,sizeof(r.name),"awdl%u",unit);
        return true;
    }
    bool withdraw() { assert(controller->work.gate && !bsd); withdrawn=true; return true; }
    void stop(IO80211Controller *c) { assert(c==controller && started && !bsd); started=false; }
    void detach(IO80211Controller *c) { assert(c==controller && !started && attached); attached=false; }
    ~OrchardPeerInterface() override { assert(!started && !attached); }
};
struct OrchardPeerPort: IONetworkInterface {
    OrchardPeerInterface *peer=nullptr;
    bool waiting=false,blocked=false,base=false;
    bool configure(OrchardPeerInterface *p,IO80211SkywalkInterface *) {
        assert(p->started); peer=p; return fault!=10;
    }
    void registerService() {
        assert(!peer->controller->work.gate && parent && !waiting);
        waiting=true;
        if (fault==15) peer->controller->abortOffer();
    }
    bool published() const { return waiting && peer->bsd; }
    bool drained() const { return !base && !published(); }
    auto getProvider() const { return peer; }
    bool quiesce() {
        assert(peer->controller->work.gate);
        if (blocked) return false;
        peer->bsd=false; waiting=false; return true;
    }
};
class MarvellW8897Controller;
#include "PeerOwner.hpp"

namespace MarvellW8897MlanHost {
bool replyPeer(Context *,const orchard_peer_registration &,orchard_sync_key,
               uint64_t &,orchard_sync_request *) { return false; }
struct Context {
    orchard_peer_registration first{},second{};
    bool ready=false,accept=true;
    unsigned reads=0,changeAt=0;
};
bool readPeer(Context *ctx,uint64_t token,bool fresh,orchard_peer_registration &out) {
    assert(token==21);
    if ((fresh && !ctx->ready) || (!fresh && fault==1)) return false;
    auto &r=fresh ? ctx->second : ctx->first;
    if (now<r.sampled_ns || now-r.requested_ns>=100000000) return false;
    out=r;
    if (fresh && ++ctx->reads==ctx->changeAt) ++out.channel;
    return true;
}
bool renewPeer(Context *ctx,uint64_t token,uint64_t bound) {
    assert(token==21 && !ctx->second.probe && bound==now);
    ctx->second=ctx->first;
    ctx->second.probe+=3;
    ctx->second.requested_ns=ctx->second.sampled_ns=now;
    return ctx->accept;
}
}

class MarvellW8897Controller: public IO80211Controller {
public:
    MarvellW8897MlanHost::Context *fMlanContext=nullptr;
    IO80211SkywalkInterface *wifi=nullptr;
    OrchardPeerOwner owner;
    bool get(IONetworkInterface *&p) override { return owner.offer(p); }
    void abortOffer() override { assert(!owner.stop()); }
};
#include "PeerOwner.inc"

static bool grant=true;
static bool allow(IO80211Controller *,const void *data,unsigned size) {
    return grant && data && size==32;
}
static bool current(IO80211Controller *c,const orchard_peer_registration &r) {
    return fault!=11 && c->work.gate && r.association==5;
}
struct Scenario {
    MarvellW8897Controller c;
    IO80211SkywalkInterface station;
    MarvellW8897MlanHost::Context host;
    OrchardPeerOwner &owner=c.owner;
    apple80211_virt_if_create_data request{1,{2,0,0,0,0,2},0,6,{}};
    Scenario() {
        grant=true;
        now=100000;
        allocated=0;
        c.fMlanContext=&host;
        c.wifi=&station;
        station.controller=&c;
        host.first={{1,3},5,21,now-1000,now,0x102,{{2,0,0,0,0,1},{2,0,0,0,0,2}},{2,0,0,0,0,3},6};
        assert(orchard_registration_valid(&host.first));
    }
    bool begin() {
        IONetworkInterface *out=nullptr;
        assert(!c.get(out) && !out && !owner.publish());
        return owner.prepare(&c,21,{current},allow);
    }
    void build() {
        assert(begin() && !owner.publish());
        c.work.gate=false;
        c.work.thread=true;
        assert(!owner.publish());
        c.work.thread=false;
        assert(owner.publish() && !owner.publish());
        c.work.gate=true;
        assert(!owner.witness());
        auto port=client();
        assert(port->waiting && !port->published());
        now+=500000000;
        port->open=true;
        port->base=true;
        port->peer->bsd=true;
        assert(owner.witness() && !owner.witness());
    }
    OrchardPeerPort *client() { assert(c.client); return static_cast<OrchardPeerPort *>(c.client); }
    void verify() {
        build();
        assert(!owner.refresh());
        c.work.gate=false;
        assert(owner.refresh() && !owner.refresh());
        c.work.gate=true;
        assert(owner.create(&station,&request)!=kIOReturnSuccess);
        assert(!request.bsd_name[0]);
        host.ready=true;
    }
    void close() {
        c.work.gate=true;
        assert(owner.stop() && !owner.retire() && !owner.disconnect());
        c.work.gate=false;
        assert(owner.disconnect() && !owner.disconnect() && !owner.retire());
        c.work.gate=true;
        if (c.client) {
            assert(c.terminations==1 && !owner.retire());
            auto port=client();
            assert(!port->published() && !port->peer->bsd);
            port->inactive=true;
            assert(!owner.retire());
            port->parent=false;
            if (port->open) assert(!owner.retire());
            port->open=false;
            if (port->base) assert(!owner.retire());
            port->base=false;
        }
        assert(owner.retire() && !owner.retire() && !begin());
    }
    ~Scenario() {
        assert(!blocks && station.refs==1 && c.refs==1 && station.bsd && station.role==1 && c.wifi==&station);
    }
};

int main() {
    for (fault=1;fault<=11;++fault) {
        Scenario s;
        assert(!s.begin());
        assert(!s.owner.witness() && !s.owner.publish());
    }
    for (fault=12;fault<=15;++fault) {
        Scenario s;
        assert(s.begin());
        s.c.work.gate=false;
        assert(!s.owner.publish());
        s.close();
    }
    fault=0;
    {
        Scenario s;
        s.build();
        s.c.work.gate=false;
        s.host.accept=false;
        assert(!s.owner.refresh() && !s.owner.refresh());
        s.close();
    }
    for (unsigned i=0;i<24;++i) {
        Scenario s;
        s.verify();
        auto &p=s.host.second;
        switch (i) {
        case 0: ++p.channel; break;
        case 1: p.local[0][4]^=1; break;
        case 2: p.local[1][4]^=1; break;
        case 3: p.bssid[4]^=1; break;
        case 4: ++p.association; break;
        case 5: ++p.adapter; break;
        case 6: ++p.probe; break;
        case 7: --p.requested_ns; break;
        case 8: p.epoch[0]+=2; break;
        case 9: p.epoch[1]+=2; break;
        case 10: now+=100000000; break;
        case 11: --now; break;
        case 12: s.host.changeAt=1; break;
        case 13: s.host.changeAt=2; break;
        case 14: s.host.changeAt=3; break;
        case 15: s.c.work.gate=false; break;
        case 16: s.c.prohibited=true; break;
        case 17: s.c.fMlanContext=nullptr; break;
        case 18: ++s.client()->peer->unit; break;
        case 19: s.client()->peer->bsd=false; break;
        case 20: grant=false; break;
        case 21: s.station.role=6; break;
        case 22: s.station.inactive=true; break;
        case 23: s.c.wifi=nullptr; break;
        }
        auto original=s.request;
        assert(s.owner.create(&s.station,&s.request)!=kIOReturnSuccess);
        assert(!memcmp(&original,&s.request,sizeof(original)));
        s.station.role=1;
        s.c.wifi=&s.station;
        s.close();
    }
    for (unsigned i=0;i<2;++i) {
        Scenario s;
        s.verify();
        if (i) now+=99999999;
        assert(s.owner.create(s.client()->peer,&s.request)!=kIOReturnSuccess);
        assert(s.owner.create(&s.station,&s.request)==kIOReturnSuccess && !strcmp(s.request.bsd_name,"awdl8"));
        memset(s.request.bsd_name,0,sizeof(s.request.bsd_name));
        s.client()->blocked=true;
        assert(!s.owner.stop() && s.owner.create(&s.station,&s.request)!=kIOReturnSuccess);
        s.client()->blocked=false;
        s.close();
    }
    assert(!objects && !blocks);
    puts("Peer owner: 2 accepted, 16 interrupted builds and 24 stale claims. Station retained, no live device.");
}
