// SPDX-License-Identifier: GPL-2.0-only
#ifdef KERNEL
#error "Host-only data-link fixture"
#endif
#include <cassert>
#include <atomic>
#include <mutex>
#include <thread>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <cstdint>
#include "PeerRegistration.h"

using IOReturn=int;
using UInt32=uint32_t;
using SInt32=int32_t;
using IOOptionBits=unsigned;
using mbuf_t=unsigned *;
enum { kIOReturnSuccess=0,kIOReturnNotReady=1,kIOReturnOutputDropped=2,APPLE80211_VIF_AWDL=6,
       kIONetworkInterfaceRegisteredState=1,kIONetworkInterfaceDisabledState=4,
       IFF_UP=1,IFF_RUNNING=0x40,IFF_PROMISC=0x100,IFF_ALLMULTI=0x200,IFF_MULTICAST=0x8000,
       SIOCSIFFLAGS=11,SIOCADDMULTI=12,SIOCDELMULTI=13,IFNAMSIZ=16,kIOReturnOutputSuccess=0 };
constexpr bool kOSBooleanTrue=true;
constexpr auto kIOMACAddress="IOMACAddress",kIOInterfaceUnit="Unit",kIOInterfaceNamePrefix="Prefix";
constexpr uint8_t mainMac[]={2,0,0,0,0,1},otherMac[]={2,0,0,0,0,2};
static void mbuf_freem(mbuf_t m) { assert(m && !*m); ++*m; }

struct Ifnet {
#ifdef ORCHARD_PEER_SUBTYPE
    UInt32 extra=0;
#endif
    const char *prefix="awdl";
    unsigned index=2,unit=7,flags=0,length=6;
    uint8_t addr[6]{};
    bool unreadable=false,noWrite=false,ignore=false;
    unsigned changes=0;
    void (*during)(void *)=nullptr;
    void *object=nullptr;
};
using ifnet_t=Ifnet *;
static auto ifnet_name(ifnet_t n) { return n->prefix; }
static auto ifnet_flags(ifnet_t n) { return n->flags; }
static auto ifnet_unit(ifnet_t n) { return n->unit; }
static auto ifnet_index(ifnet_t n) { return n->index; }
static auto ifnet_addrlen(ifnet_t n) { return n->length; }
static int ifnet_lladdr_copy_bytes(ifnet_t n,void *dst,unsigned k) {
    assert(n && k==6);
    if (n->unreadable) return -1;
    memcpy(dst,n->addr,k);
    return 0;
}
static int ifnet_set_lladdr(ifnet_t n,void *src,unsigned k) {
    assert(k==6 && !strcmp(n->prefix,"awdl") && n->flags==IFF_MULTICAST && !memcmp(src,otherMac,6));
    ++n->changes;
    if (n->noWrite) return -1;
    if (!n->ignore) memcpy(n->addr,src,6);
    if (n->during) n->during(n->object);
    return 0;
}
struct ifnet_init_params { const void *uniqueid; unsigned uniqueid_len; };

struct OSObject {
    int refs=1;
    unsigned calls=0,fail=0;
    bool inactive=false;
    virtual void free() {}
    void retain() { assert(refs>0); ++refs; }
    void release() { assert(refs>1); --refs; }
    bool isInactive() const { return inactive; }
    template<class... Args> bool setProperty(const char *,Args...) { return ++calls!=fail; }
};
#define OSDeclareDefaultStructors(t)
#define OSSafeReleaseNULL(p) do { if (p) (p)->release(); (p)=nullptr; } while (0)
using IOOutputAction=UInt32(OSObject::*)(mbuf_t,void *);
struct IOService: OSObject {};
struct IONetworkController: IOService {
    unsigned sent=0;
    UInt32 output(mbuf_t,void *) { ++sent; return 0; }
};
struct Work {
#ifdef ORCHARD_PEER_TRY_PUBLISH
    unsigned misses=0,tries=0;
#endif
    bool gated=false,thread=false;
    unsigned actions=0,refuse=0;
#ifdef ORCHARD_PEER_BIND_GUARD
    UInt32 *disableOnEntry=nullptr,*disableOnExit=nullptr;
    bool fresh=true,expireOnEntry=false,expireOnExit=false;
    void *checkpoint=nullptr;
    void (*beforeWait)(void *)=nullptr;
    void (*afterWait)(void *)=nullptr;
#endif
    bool inGate() const { return gated; }
    bool onThread() const { return thread; }
    template<class F> IOReturn runAction(F fn,OSObject *self,void *arg,void *,void *,void *) {
        assert(!gated);
        if (++actions==refuse) return kIOReturnNotReady;
#ifdef ORCHARD_PEER_BIND_GUARD
        if (beforeWait) beforeWait(checkpoint);
#endif
        gated=true;
#ifdef ORCHARD_PEER_BIND_GUARD
        if (disableOnEntry) *disableOnEntry|=kIONetworkInterfaceDisabledState;
        if (expireOnEntry) fresh=false;
#endif
        auto rc=fn(self,arg,nullptr,nullptr,nullptr);
        gated=false;
#ifdef ORCHARD_PEER_BIND_GUARD
        if (disableOnExit) *disableOnExit|=kIONetworkInterfaceDisabledState;
        if (expireOnExit) fresh=false;
        if (afterWait) afterWait(checkpoint);
#endif
        return rc;
    }
};
struct IO80211SkywalkInterface: IOService {
    IONetworkController *card=nullptr;
    ifnet_t network=nullptr;
    unsigned role=1;
    IONetworkController *getController() const { return card; }
    unsigned getInterfaceRole() const { return role; }
    ifnet_t getBSDInterface() const { return network; }
};
#include "peer_group_bsd.inc"
namespace orchard::wifi {
struct PeerPortReport { unsigned stationIndex; uint8_t stationMac[6]; };
}
struct OrchardPeerInterface: IO80211SkywalkInterface {
    struct {
        void *host=nullptr;
        bool (*output)(void *,const orchard_peer_registration &,mbuf_t)=nullptr;
        bool (*paired)(void *,const orchard_peer_registration &)=nullptr;
        bool (*groups)(void *,const orchard_peer_registration &,const orchard_groups *,uint64_t &)=nullptr;
    } ops;
    Work *queue=nullptr;
    orchard_peer_registration binding{};
    bool valid=true,failed=false,partial=false,stale=false,up=false,hold=false,loseGroup=false;
    unsigned prepares=0,finalizes=0;
#ifdef ORCHARD_PEER_SUBTYPE
    UInt32 appleMask=0x3e0000;
#endif
    bool current() const { return queue->gated && valid && !inactive; }
    bool attachmentCurrent() const { return current(); }
    const uint8_t *portAddress(unsigned slot) const { return binding.local[slot]; }
#ifdef ORCHARD_PEER_RELAY
    uint8_t observed[6]{};
    bool confirmed=true;
#ifdef ORCHARD_PEER_BIND_GUARD
    UInt32 *disableInPrepare=nullptr;
    bool expireInPrepare=false;
    void (*inPrepare)(void *)=nullptr;
    void (*onFinalize)(void *)=nullptr;
#endif
    bool stationAddress(uint8_t (&out)[6]) const {
        assert(current());
        if (!confirmed) return false;
        memcpy(out,observed,6);
        return true;
    }
#endif
    bool inspect(IO80211SkywalkInterface *station,orchard::wifi::PeerPortReport &report) {
        assert(current() && network && station->network!=network);
        report.stationIndex=station->network->index;
        memcpy(report.stationMac,station->network->addr,6);
        return !stale && !memcmp(network->addr,binding.local[1],6);
    }
    IOReturn prepareBSDInterface(ifnet_t n,unsigned) {
        assert(current() && !network);
        ++prepares;
        if (!failed || partial) network=n;
#ifdef ORCHARD_PEER_BIND_GUARD
        if (disableInPrepare) *disableInPrepare|=kIONetworkInterfaceDisabledState;
        if (expireInPrepare) queue->fresh=false;
        if (inPrepare) inPrepare(queue->checkpoint);
#endif
#ifdef ORCHARD_PEER_SUBTYPE
        if (!failed) n->extra=appleMask;
#endif
        if (up) n->flags|=IFF_UP;
        if (loseGroup) n->flags&=~IFF_MULTICAST;
        return failed;
    }
    void finalizeBSDInterface(ifnet_t n,unsigned) {
        assert(queue->gated && n==network);
        ++finalizes;
        if (!hold) network=nullptr;
#ifdef ORCHARD_PEER_BIND_GUARD
        if (onFinalize) onFinalize(queue->checkpoint);
#endif
    }
};
struct IOEthernetInterface: IOService {
    IONetworkController *driver=nullptr;
    OSObject *target=nullptr;
    IOOutputAction action=nullptr;
    ifnet_t fn=nullptr;
    bool baseFailure=false,baseParams=false;
    unsigned joins=0,leaves=0;
    UInt32 state=0;
    UInt32 getInterfaceState() const { return state; }
    unsigned mtu=1500;
    bool setMaxTransferUnit(unsigned value) { mtu=value; return true; }
    unsigned getMaxTransferUnit() const { return mtu; }
    bool setFlags(unsigned a,unsigned b=0) {
        assert(fn && !(a&b) && (a|b)==IFF_RUNNING);
        if (fn->noWrite) return false;
        if (!fn->ignore) fn->flags=(fn->flags|a)&~b;
        if (fn->during) fn->during(fn->object);
        return true;
    }
    bool init(IONetworkController *x) {
        driver=x;
        return registerOutputHandler(x,static_cast<IOOutputAction>(&IONetworkController::output));
    }
    virtual bool registerOutputHandler(OSObject *t,IOOutputAction a) { target=t; action=a; return true; }
    IONetworkController *getController() const { return driver; }
    ifnet_t getIfnet() const { return fn; }
    virtual const char *getNamePrefix() const { return "en"; }
    virtual IOService *getProvider() const { return driver; }
    virtual SInt32 performCommand(IONetworkController *,unsigned long,void *,void *) { assert(false); }
    virtual bool initIfnetParams(ifnet_init_params *) { return !baseParams; }
#ifdef ORCHARD_PEER_SUBTYPE
    unsigned selections=0;
    UInt32 getExtraFlags() const { assert(joins && fn && !leaves); return fn->extra; }
    bool rejectType=false;
    void (*duringType)(IOEthernetInterface *)=nullptr;
    bool setInterfaceSubType(UInt32 sub) {
        assert(sub==3 && !joins && !leaves && !selections);
        ++selections;
        if (duringType) duringType(this);
        return !rejectType;
    }
#endif
    virtual IOReturn attachToDataLinkLayer(IOOptionBits,void *) {
#ifdef ORCHARD_PEER_SUBTYPE
        assert(selections==1);
#endif
        ++joins;
        return baseFailure;
    }
    virtual void detachFromDataLinkLayer(IOOptionBits,void *) { assert(joins && !leaves); ++leaves; }
};
static std::atomic<bool> stackWaiting;
static unsigned refuseNthMutex,liveMutexes;
using IORecursiveLock=std::recursive_mutex;
static IORecursiveLock *IORecursiveLockAlloc() {
    if (refuseNthMutex && !--refuseNthMutex) return nullptr;
    ++liveMutexes;
    return new IORecursiveLock;
}
static void IORecursiveLockFree(IORecursiveLock *l) { assert(l && liveMutexes); --liveMutexes; delete l; }
static void IORecursiveLockLock(IORecursiveLock *l) {
    stackWaiting=true;
    l->lock();
}
static bool IORecursiveLockTryLock(IORecursiveLock *l) { return l->try_lock(); }
static void IORecursiveLockUnlock(IORecursiveLock *l) { l->unlock(); }
#ifdef ORCHARD_PEER_EARLY_MAC
static uint64_t clockNow=100;
static uint64_t mach_continuous_time() { return clockNow; }
static void absolutetime_to_nanoseconds(uint64_t v,uint64_t *out) { *out=v; }
#endif
#include "PeerPort.hpp"
#include "PeerPort.inc"

class OrchardPeerOwner {
public:
#ifdef ORCHARD_PEER_REPLY_TEST
    template<class Callback>
    static void receiving(OrchardPeerPort &port,Callback callback) {
#ifdef ORCHARD_PEER_REPLY
        OrchardPeerPort::Delivery delivery(port);
        assert(delivery);
#endif
        OrchardPeerPort::Turn turn(port);
        assert(turn && port.online(port.getIfnet()));
#ifdef ORCHARD_PEER_REPLY
        assert(turn.handoffInput(delivery));
#endif
        callback();
    }
#ifdef ORCHARD_PEER_REPLY
    static bool deliveryFree(OrchardPeerPort &port) {
        OrchardPeerPort::Delivery d(port);
        return bool(d);
    }
    static void wrongPort(OrchardPeerPort &port,OrchardPeerPort &other) {
        OrchardPeerPort::Delivery mine(port),nested(port),foreign(other);
        OrchardPeerPort::Turn turn(port);
        assert(mine && !nested && foreign && turn);
        assert(!turn.handoffInput(foreign) && !turn.handoffInput(nested));
        assert(turn && turn.handoffInput(mine));
        assert(!turn && !turn.handoffInput(mine));
    }
#endif
#endif
#ifdef ORCHARD_PEER_RELAY
#ifdef ORCHARD_PEER_BIND_GUARD
    static bool available(OrchardPeerPort &port) {
        OrchardPeerPort::Turn turn(port);
        return bool(turn);
    }
    static bool advance(OrchardPeerPort &port,UInt32 &step) {
#ifdef ORCHARD_PEER_TRY_PUBLISH
        auto enter=[](void *raw,const void *queue,OrchardBindPermit::Body fn,void *arg) {
            auto &work=*static_cast<Work *>(raw);
            assert(queue==&work && !work.inGate() && !work.onThread());
            ++work.tries;
            if (work.misses) { --work.misses; return false; }
            return work.runAction([&](OSObject *,void *ctx,void *,void *,void *) {
                return fn(ctx) ? kIOReturnSuccess : kIOReturnNotReady;
            },nullptr,arg,nullptr,nullptr,nullptr)==kIOReturnSuccess;
        };
#endif
        return port.bindRegistered(step,{port.peer->queue,[](const void *context) {
            return static_cast<const Work *>(context)->fresh;
        }
#ifdef ORCHARD_PEER_TRY_PUBLISH
        ,port.peer->queue,enter
#endif
        });
    }
#else
    static bool advance(OrchardPeerPort &port,UInt32 &step) { return port.bindRegistered(step); }
#endif
#endif
    static void allow(OrchardPeerPort &port) { port.allowOutput(); }
#ifdef ORCHARD_PEER_INTENT
    static void resume(OrchardPeerPort &port) { port.resumeRequested(); }
#endif
    static bool current(OrchardPeerPort &port) { return port.groupsCurrent(); }
};

#ifdef ORCHARD_PEER_EARLY_MAC
constexpr bool earlyAddress=true;
#else
constexpr bool earlyAddress=false;
#endif

struct Harness {
    IONetworkController card,foreign;
    Ifnet sta,child;
    IO80211SkywalkInterface station;
    OrchardPeerInterface peer;
    OrchardPeerPort port;
    Work queue;
#ifdef ORCHARD_PEER_RELAY
    UInt32 step=0;
    bool advance() { return OrchardPeerOwner::advance(port,step); }
#endif
    Harness() {
        sta.prefix="en"; sta.index=1;
        child.flags=IFF_MULTICAST;
        memcpy(sta.addr,mainMac,6);
        memcpy(child.addr,mainMac,6);
        station.card=peer.card=&card;
        station.network=&sta;
        peer.queue=&queue;
        peer.role=6;
        port.fn=&child;
        memcpy(peer.binding.local[0],mainMac,6);
        memcpy(peer.binding.local[1],otherMac,6);
#ifdef ORCHARD_PEER_RELAY
        memcpy(peer.observed,mainMac,6);
#endif
    }
    IOReturn attach() {
        auto result=port.attachToDataLinkLayer(0,nullptr);
#ifdef ORCHARD_PEER_RELAY
        if (result) return result;
        const auto changes=child.changes;
        assert(!queue.actions && !port.leaves && changes<=unsigned(earlyAddress) && !peer.prepares);
#ifdef ORCHARD_PEER_EARLY_MAC
        if (!advance()) {
            assert(!step && !port.published() && !queue.actions && port.quiesce());
            port.detachFromDataLinkLayer(0,nullptr);
            return kIOReturnNotReady;
        }
        assert(!step && !port.published() && !queue.actions);
#else
        assert(advance()!=port.inactive && !step && !port.published() && !queue.actions);
#endif
        port.state=kIONetworkInterfaceRegisteredState;
        for (unsigned i=1;i<=3;++i) {
            if (!advance()) {
                if (earlyAddress) assert(changes==child.changes);
                assert(!port.leaves && !port.published());
                assert(port.quiesce());
                port.detachFromDataLinkLayer(0,nullptr);
                return kIOReturnNotReady;
            }
            assert(step==i && port.published()==(i==3));
            if (earlyAddress) assert(changes==child.changes);
        }
#endif
        return result;
    }
    bool configure() {
        queue.gated=true;
#ifdef ORCHARD_PEER_EARLY_MAC
        const bool ok=port.configure(&peer,&station,100);
#else
        const bool ok=port.configure(&peer,&station);
#endif
        queue.gated=false;
        return ok;
    }
    void blocked() {
        unsigned packet=0;
        assert(port.target==&port && port.action);
        assert((port.target->*port.action)(&packet,nullptr)==kIOReturnOutputDropped);
        assert((port.target->*port.action)(nullptr,nullptr)==kIOReturnOutputDropped);
        assert(packet==1 && card.sent==0 && !card.calls);
        assert(port.performCommand(&card,0,nullptr,nullptr)==EOPNOTSUPP);
    }
    void bind() {
        assert(configure() && !configure() && port.mtu==1484);
        assert(port.getProvider()==&card && !strcmp(port.getNamePrefix(),"awdl"));
        assert(port.calls==2 && !station.calls && !peer.calls);
        ifnet_init_params params{};
        assert(port.initIfnetParams(&params) && params.uniqueid_len==6 && !memcmp(params.uniqueid,otherMac,6));
        blocked();
        assert(port.registerOutputHandler(&card,static_cast<IOOutputAction>(&IONetworkController::output)));
        blocked();
    }
    ~Harness() {
        assert(!sta.changes && !card.sent && !foreign.sent && !card.calls && !station.calls);
        port.free();
        assert(peer.refs==1 && station.refs==1);
    }
};

#ifdef ORCHARD_PEER_REPLY_TEST
static void inputResponse() {
    Harness h;
    h.bind();
    assert(!h.attach());
    OrchardPeerOwner::allow(h.port);
    unsigned sent=0,drops=0;
    h.peer.ops.host=&sent;
    h.peer.ops.paired=[](void *,const orchard_peer_registration &) { return true; };
    h.peer.ops.output=[](void *ctx,const orchard_peer_registration &,mbuf_t) {
        ++*static_cast<unsigned *>(ctx);
        return true;
    };
    h.child.flags|=IFF_UP;
    assert(!h.port.performCommand(&h.card,SIOCSIFFLAGS,&h.child,nullptr));
    auto reply=[&] {
        unsigned packet=0;
        auto rc=(h.port.target->*h.port.action)(&packet,nullptr);
        assert(packet==1);
        if (rc==kIOReturnOutputDropped) ++drops;
        else assert(rc==kIOReturnOutputSuccess);
    };
    for (unsigned i=0;i<64;++i) {
        OrchardPeerOwner::receiving(h.port,[&] {
            if (i&1) std::thread(reply).join();
            else reply();
        });
    }
    std::printf("Inbound turn: %u accepted replies, %u drops. Host only.\n",sent,drops);
#ifdef ORCHARD_PEER_REPLY
    assert(sent==64 && !drops);
#else
    assert(!sent && drops==64);
#endif
    assert(h.port.quiesce());
    h.port.detachFromDataLinkLayer(0,nullptr);
    assert(h.port.drained());
}
#endif

#if defined(ORCHARD_PEER_REPLY_TEST) && defined(ORCHARD_PEER_REPLY)
static void detachDuringInput() {
    Harness h;
    h.bind();
    assert(!h.attach());
    OrchardPeerOwner::allow(h.port);
    {
        Harness other;
        assert(other.configure());
        OrchardPeerOwner::wrongPort(h.port,other.port);
    }
    h.peer.ops.host=&h;
    h.peer.ops.paired=[](void *,const orchard_peer_registration &) { return true; };
    h.peer.ops.output=[](void *,const orchard_peer_registration &,mbuf_t) {
        assert(false && "no output after closing");
        return false;
    };
    h.child.flags|=IFF_UP;
    assert(!h.port.performCommand(&h.card,SIOCSIFFLAGS,&h.child,nullptr));
    stackWaiting=false;
    std::atomic<bool> returned{false};
    std::thread stack;
    OrchardPeerOwner::receiving(h.port,[&] {
        assert(!OrchardPeerOwner::deliveryFree(h.port));
        stack=std::thread([&] {
            assert(!OrchardPeerOwner::deliveryFree(h.port));
            h.port.detachFromDataLinkLayer(0,nullptr);
            returned=true;
        });
        while (!stackWaiting && !returned) std::this_thread::yield();
        assert(!returned && !h.port.published() && !h.port.drained() && !h.port.quiesce());
        unsigned packet=0;
        assert((h.port.target->*h.port.action)(&packet,nullptr)==kIOReturnOutputDropped && packet==1);
    });
    stack.join();
    assert(returned && h.port.drained() && h.port.leaves==1 && !h.peer.network && h.peer.finalizes==1);
}
#endif

static void concurrentDetach() {
    struct Flight {
        std::atomic<bool> inside{false},release{false},returned{false};
    } flight;
    Harness h;
    h.bind();
    assert(!h.attach());
    OrchardPeerOwner::allow(h.port);
    h.peer.ops.host=&flight;
    h.peer.ops.paired=[](void *,const orchard_peer_registration &) { return true; };
    h.peer.ops.output=[](void *ctx,const orchard_peer_registration &,mbuf_t) {
        auto &f=*static_cast<Flight *>(ctx);
        f.inside=true;
        while (!f.release) std::this_thread::yield();
        return true;
    };
    h.child.flags|=IFF_UP;
    assert(!h.port.performCommand(&h.card,SIOCSIFFLAGS,&h.child,nullptr));
    stackWaiting=false;
    unsigned packet=0;
    std::thread output([&] {
        assert((h.port.target->*h.port.action)(&packet,nullptr)==kIOReturnOutputSuccess);
    });
    while (!flight.inside) std::this_thread::yield();
    std::thread stack([&] {
        h.port.detachFromDataLinkLayer(0,nullptr);
        flight.returned=true;
    });
    while (!stackWaiting && !flight.returned) std::this_thread::yield();
    assert(!flight.returned && !h.port.published() && !h.port.drained());
    assert(!h.port.quiesce());
    flight.release=true;
    stack.join();
    output.join();
    assert(flight.returned && packet==1 && h.port.drained());
    assert(h.port.leaves==1 && !h.peer.network && h.peer.finalizes==1);
}

static void check_group_port() {
    struct Groups {
        Harness h;
        orchard_group_queue queue{};
        unsigned fault=0;
        int call(unsigned long cmd) {
            return h.port.performCommand(&h.card,cmd,&h.child,nullptr);
        }
        bool current() { return OrchardPeerOwner::current(h.port); }
    } g;
    auto &h=g.h;
    h.bind();
    assert(!h.attach());
    OrchardPeerOwner::allow(h.port);
    h.peer.ops.host=&g;
    h.peer.ops.paired=[](void *,const orchard_peer_registration &) { return true; };
    h.peer.ops.groups=[](void *v,const orchard_peer_registration &r,const orchard_groups *s,uint64_t &rev) {
        auto &ctx=*static_cast<Groups *>(v);
        assert(!memcmp(r.local[1],otherMac,6));
        if (!s) {
            assert(!rev && !ctx.current());
            rev=orchard_group_notice(&ctx.queue);
            return ctx.fault!=1;
        }
        if (ctx.fault==2) return false;
        if (ctx.fault==3) assert(ctx.call(SIOCDELMULTI)==EBUSY);
        return orchard_group_post(&ctx.queue,rev,s)!=0;
    };
    assert(g.call(SIOCADDMULTI)==ENXIO && !g.current());
    member(0,5,2,251);
    h.child.flags|=IFF_UP;
    assert(!g.call(SIOCSIFFLAGS) && g.current() && g.queue.desired.entries.count==1);
    member(1,0,2,1);
    assert(!g.call(SIOCADDMULTI) && g.current() && g.queue.desired.entries.count==2);
    assert(h.port.performCommand(&h.foreign,SIOCDELMULTI,&h.child,nullptr)==EINVAL);
    assert(g.current() && memberships.fn==&h.child);
    assert(h.port.performCommand(&h.card,SIOCDELMULTI,&h.sta,nullptr)==ENXIO && !g.current());
    memberships.list[1]=nullptr;
    memberships.fail=1;
    assert(g.call(SIOCDELMULTI)==ENXIO && !g.current() && g.queue.desired.entries.count==2);
    assert(!orchard_group_fresh(&g.queue,g.queue.desired.revision));
    memberships.fail=0;
    for (unsigned i=1;i<=3;++i) {
        g.fault=i;
        assert(g.call(SIOCDELMULTI)==ENXIO && !g.current());
        g.fault=0;
        assert(!g.call(SIOCDELMULTI) && g.current() && g.queue.desired.entries.count==1);
    }
    const auto rev=g.queue.desired.revision;
    h.child.flags&=~IFF_UP;
    assert(!g.call(SIOCSIFFLAGS) && !g.current());
    assert(!g.queue.desired.entries.count && g.queue.desired.revision>rev);
    h.child.flags|=IFF_UP;
    assert(!g.call(SIOCSIFFLAGS) && g.current() && g.queue.desired.entries.count==1);
    h.port.detachFromDataLinkLayer(0,nullptr);
    assert(h.port.drained() && g.call(SIOCADDMULTI)==ENXIO && !g.current());
    memberships={};
    puts("Peer subscriptions: up, add, revoke, overlapping delete, recover, down, rejoin, detach.");
}

#ifdef ORCHARD_PEER_RELAY
#ifdef ORCHARD_PEER_BIND_GUARD
#if defined(ORCHARD_PEER_CHILD_ID) || defined(ORCHARD_PEER_REPLACEMENT_TEST)
static bool bindReplacement() {
    unsigned advanced=0,changed=0,prepared=0;
    for (unsigned i=0;i<6;++i) {
        Harness h;
        h.bind();
        assert(!h.port.attachToDataLinkLayer(0,nullptr));
        h.port.state=kIONetworkInterfaceRegisteredState;
        assert(h.advance() && h.step==1);
        if (i>=3) assert(h.advance() && h.step==2);
        const auto before=h.step;
        struct Swap { Harness &h; Ifnet copy; } swap{h,h.child};
        swap.copy.changes=0;
        h.queue.checkpoint=&swap;
        auto replace=[](void *ctx) {
            auto &s=*static_cast<Swap *>(ctx);
            s.h.port.fn=&s.copy;
        };
        switch (i%3) {
        case 0: replace(&swap); break;
        case 1: h.queue.beforeWait=replace; break;
        case 2: h.queue.afterWait=replace; break;
        }
        const bool ok=h.advance();
        advanced+=unsigned(ok || h.step!=before || h.port.published());
        changed+=swap.copy.changes;
        prepared+=unsigned(h.peer.network==&swap.copy);
        h.queue.beforeWait=h.queue.afterWait=nullptr;
        h.port.fn=h.peer.network ? h.peer.network : &h.child;
        assert(h.port.quiesce());
        h.port.detachFromDataLinkLayer(0,nullptr);
        assert(h.port.drained() && h.port.leaves==1 && h.peer.prepares==h.peer.finalizes);
    }
    std::printf("Peer replacement: %u/6 advanced, %u address writes, %u replacement preparations.\n",
                advanced,changed,prepared);
    return !advanced && !changed && !prepared;
}
#endif

static bool withdrawalIdentity() {
    unsigned wrong=0;
    for (unsigned i=0;i<4;++i) {
        Harness h;
        h.bind();
        assert(!h.port.attachToDataLinkLayer(0,nullptr));
        h.port.state=kIONetworkInterfaceRegisteredState;
        assert(h.advance() && h.advance() && h.step==2);
        h.queue.expireOnExit=i&1;
        assert(h.advance()==!(i&1));
        assert(h.peer.prepares==1 && h.peer.network==&h.child);
        Ifnet replacement=h.child; // even a reused index, unit and MAC are insufficient
        h.port.fn=&replacement;
        if (i&2) h.peer.network=&replacement;
        const bool retired=h.port.quiesce();
        wrong+=unsigned(retired || h.peer.finalizes!=0);
        assert(!h.port.published() && !h.port.drained() && !h.port.leaves);
        h.port.fn=&h.child;
        if (!retired) h.peer.network=&h.child;
        assert(h.port.quiesce());
        h.port.detachFromDataLinkLayer(0,nullptr);
        assert(h.port.drained() && h.port.leaves==1 && h.peer.finalizes==1);
    }
    // The finalizer can release its handle and change the port before returning.
    Harness h;
    h.bind();
    assert(!h.attach());
    h.queue.checkpoint=&h;
    h.peer.onFinalize=[](void *ctx) {
        auto &s=*static_cast<Harness *>(ctx);
        s.port.fn=&s.sta;
    };
    assert(!h.port.quiesce() && !h.port.published() && !h.port.drained());
    assert(h.peer.finalizes==1 && !h.peer.network && !h.port.leaves);
    h.port.fn=&h.child;
    assert(h.port.quiesce());
    h.port.detachFromDataLinkLayer(0,nullptr);
    assert(h.port.drained() && h.port.leaves==1 && h.peer.finalizes==1);
    std::printf("Peer withdrawal: %u/4 incorrectly accepted replacements.\n",wrong);
    return wrong==0;
}

#ifdef ORCHARD_PEER_TRY_PUBLISH
static void busyBind() {
    for (unsigned step:{1u,2u}) for (unsigned misses=1;misses<=7;++misses) {
        Harness h;
        h.bind();
        assert(!h.port.attachToDataLinkLayer(0,nullptr));
        h.port.state=kIONetworkInterfaceRegisteredState;
        for (unsigned i=0;i<step;++i) assert(h.advance() && h.step==i+1);
        const unsigned calls=h.queue.actions, changes=h.child.changes;
        h.queue.misses=misses;
        for (unsigned i=0;i<misses;++i) {
            assert(!h.advance() && h.step==step && h.queue.actions==calls);
            assert(!h.port.published() && !h.peer.prepares && !h.peer.network);
            assert(OrchardPeerOwner::available(h.port) && h.child.changes==changes);
        }
        for (unsigned i=step;i<3;++i) assert(h.advance() && h.step==i+1);
        assert(h.port.published() && h.queue.tries==misses+2 && h.peer.prepares==1);
        assert(h.child.changes==changes && h.peer.network==&h.child);
        h.port.detachFromDataLinkLayer(0,nullptr);
        assert(h.port.drained() && h.peer.finalizes==1 && h.port.leaves==1);
    }
    puts("Peer inner gate: 14 interrupted binds recovered, one preparation and finalization each.");
}
#endif

static bool detachAcrossBind() {
    unsigned blocked=0, stale=0, cases=0;
    for (unsigned i=0;i<4;++i) {
        Harness h;
        h.bind();
        assert(!h.port.attachToDataLinkLayer(0,nullptr));
        h.port.state=kIONetworkInterfaceRegisteredState;
        assert(h.advance() && h.step==1);
        if (i>=2) assert(h.advance() && h.step==2);
        struct Stack {
            Harness &h;
            bool entered=false,available=false;
        } stack{h};
        h.queue.checkpoint=&stack;
        auto detach=[](void *ctx) {
            auto &s=*static_cast<Stack *>(ctx);
            assert(!s.entered && !s.h.queue.inGate());
            s.entered=true;
            s.h.queue.beforeWait=s.h.queue.afterWait=nullptr;
            // Simulate the stack owning a resource needed for queue progress.
            // Probe first: a regression must fail this test rather than hang it.
            std::thread thread([&] {
                auto &port=s.h.port;
                s.available=OrchardPeerOwner::available(port);
                if (s.available) port.detachFromDataLinkLayer(0,nullptr);
            });
            thread.join();
        };
        if (i%2) h.queue.afterWait=detach;
        else h.queue.beforeWait=detach;
        const auto before=h.step;
        const bool advanced=h.advance();
        assert(stack.entered);
        ++cases;
        if (!stack.available) ++blocked;
        if (advanced || before!=h.step || h.port.published()) ++stale;
        if (stack.available) {
            assert(h.child.changes==unsigned(earlyAddress || i>=2) && h.peer.prepares==unsigned(i==3));
            assert(h.port.drained());
        }
        assert(h.port.quiesce());
        h.port.detachFromDataLinkLayer(0,nullptr);
        assert(h.port.drained() && h.port.leaves==1 && h.peer.prepares==h.peer.finalizes);
        h.blocked();
    }
    std::printf("Peer bind: %u waits, %u blocked detaches, %u stale advances.\n",cases,blocked,stale);
    return !blocked && !stale;
}

#if defined(ORCHARD_PEER_EARLY_MAC) || defined(ORCHARD_PEER_MAC_TEST)
static bool addressCallback() {
    unsigned blocked=0,late=0;
    for (unsigned i=0;i<2;++i) {
        Harness h;
        if (i) h.peer.observed[4]=h.sta.addr[4]=h.child.addr[4]=7;
        h.bind();
        struct Callback {
            Harness &h;
            bool ran=false,available=false,registered=false;
        } cb{h};
        h.child.object=&cb;
        h.child.during=[](void *ctx) {
            auto &s=*static_cast<Callback *>(ctx);
            assert(!s.ran && !s.h.queue.inGate());
            s.ran=true;
            s.registered=s.h.port.state!=0;
            // Never spin a simulated detach against the same callback:
            // check the lock from another thread, then let it return.
            std::thread probe([&] { s.available=OrchardPeerOwner::available(s.h.port); });
            probe.join();
        };
        assert(!h.port.attachToDataLinkLayer(0,nullptr));
        h.port.state=kIONetworkInterfaceRegisteredState;
        for (unsigned n=1;n<=3;++n) assert(h.advance() && h.step==n);
        assert(cb.ran && !h.sta.changes && h.child.changes==1 && h.port.published());
        blocked+=!cb.available;
        late+=cb.registered;
        h.port.detachFromDataLinkLayer(0,nullptr);
        assert(h.port.drained() && h.port.leaves==1 && h.peer.finalizes==1);
    }
    std::printf("Address callbacks: %u/2 blocked port turns, %u/2 writes after registration.\n",blocked,late);
    return !blocked && !late;
}
#endif

#ifdef ORCHARD_PEER_EARLY_MAC
static void interruptedAddress() {
    for (unsigned i=0;i<17;++i) {
        Harness h;
        h.bind();
        Ifnet copy=h.child;
        struct Fault { Harness &h; unsigned id; Ifnet &copy; } fault{h,i,copy};
        h.child.object=&fault;
        h.child.during=[](void *ctx) {
            auto &f=*static_cast<Fault *>(ctx);
            auto &h=f.h;
            assert(!h.queue.actions && !h.peer.prepares && !h.port.published() && !h.port.drained());
            assert(h.advance() && h.step==0 && !h.queue.actions);
            switch (f.id) {
            case 0: ++h.child.index; break;
            case 1: ++h.child.unit; break;
            case 2: h.port.fn=&f.copy; break;
            case 3: h.child.prefix="en"; break;
            case 4: h.child.flags|=IFF_UP; break;
            case 5: h.child.unreadable=true; break;
            case 6: h.child.addr[4]^=1; break;
            case 7: h.port.state=kIONetworkInterfaceDisabledState; break;
            case 8: h.peer.inactive=true; break;
            case 9: h.station.inactive=true; break;
            case 10: clockNow=99; break;
            case 11: clockNow=5000000100ULL; break;
            default: assert(false);
            }
        };
        if (i==12) clockNow=99;
        if (i==13) clockNow=5000000100ULL;
        if (i==14) h.port.state=kIONetworkInterfaceRegisteredState;
        if (i==15) h.child.addr[4]=18;
        if (i==16) h.port.fn=&h.sta;
        assert(!h.port.attachToDataLinkLayer(0,nullptr));
        // Restoring the visible values must not repair a failed callback.
        h.port.fn=&h.child;
        h.child.index=2; h.child.unit=7; h.child.prefix="awdl"; h.child.flags=IFF_MULTICAST;
        h.child.unreadable=h.peer.inactive=h.station.inactive=false;
        memcpy(h.child.addr,otherMac,6);
        clockNow=100;
        h.port.state=kIONetworkInterfaceRegisteredState;
        assert(!h.advance() && !h.step && !h.port.published() && !h.peer.prepares);
        assert(h.child.changes==unsigned(i<12) && !copy.changes && !h.sta.changes);
        assert(h.port.quiesce());
        h.port.detachFromDataLinkLayer(0,nullptr);
        assert(h.port.drained() && h.port.leaves==1);
    }
    puts("Address callbacks: 17 interrupted or ineligible addresses blocked before publication.");
}

static void replacedAddress() {
    for (unsigned i=0;i<6;++i) {
        Harness h;
        h.bind();
        Ifnet replacement=h.sta; // same name, address and index, different owner
        if (i%2) memcpy(h.child.addr,otherMac,6);
        assert(!h.port.attachToDataLinkLayer(0,nullptr));
        h.port.state=kIONetworkInterfaceRegisteredState;
        assert(h.advance() && h.step==1);
        switch (i/2) {
        case 0: h.station.network=&replacement; break;
        case 1: memcpy(h.child.addr,mainMac,6); break;
        case 2: h.child.addr[4]^=1; break;
        }
        assert(!h.advance() && h.step==1 && !h.port.published() && !h.peer.prepares);
        assert(h.child.changes==unsigned(!(i%2)) && !h.sta.changes && !replacement.changes);
        assert(h.port.quiesce());
        h.port.detachFromDataLinkLayer(0,nullptr);
        assert(h.port.drained() && h.port.leaves==1);
    }
    puts("Address callbacks: 6 stale station or rewritten addresses refused, no late repair.");
}
#endif

static void bindIdentity() {
    for (unsigned i=0;i<5;++i) {
        Harness h;
        h.bind();
        assert(!h.port.attachToDataLinkLayer(0,nullptr));
        h.port.state=kIONetworkInterfaceRegisteredState;
        assert(h.advance() && h.step==1);
        if (i) assert(h.advance() && h.step==2);
        h.queue.checkpoint=&h;
        switch (i) {
        case 0: h.queue.afterWait=[](void *ctx){ static_cast<Harness *>(ctx)->child.prefix="en"; }; break;
        case 1: h.peer.inPrepare=[](void *ctx){ ++static_cast<Harness *>(ctx)->sta.index; }; break;
        case 2: h.peer.inPrepare=[](void *ctx) {
            auto &h=*static_cast<Harness *>(ctx);
            h.peer.observed[3]=h.sta.addr[3]=5;
        }; break;
        case 3: h.queue.afterWait=[](void *ctx){ static_cast<Harness *>(ctx)->station.inactive=true; }; break;
        case 4:
#ifdef ORCHARD_PEER_SUBTYPE
            h.queue.afterWait=[](void *ctx){ static_cast<Harness *>(ctx)->child.extra=0; };
#else
            h.queue.afterWait=[](void *ctx){ static_cast<Harness *>(ctx)->child.prefix=nullptr; };
#endif
            break;
        }
        const auto before=h.step;
        assert(!h.advance() && h.step==before && !h.port.published() && h.child.changes==unsigned(earlyAddress || i!=0));
        h.queue.afterWait=nullptr;
        assert(h.port.quiesce());
        h.port.detachFromDataLinkLayer(0,nullptr);
        assert(h.port.drained() && h.port.leaves==1 && h.peer.prepares==h.peer.finalizes);
    }
    puts("Peer bind: 5 stale station and peer identities refused.");
}

static bool bindGuardCases() {
    unsigned failed=0;
    for (unsigned i=0;i<15;++i) {
        Harness h;
        h.bind();
        assert(!h.port.attachToDataLinkLayer(0,nullptr));
        h.port.state=kIONetworkInterfaceRegisteredState;
        const bool last=(i>=5 && i<=8) || i>=12;
        if (i!=0 && i!=9) assert(h.advance() && h.step==1);
        if (last) assert(h.advance() && h.step==2);
        switch (i) {
        case 0: h.port.state|=kIONetworkInterfaceDisabledState; break;
        case 1: h.queue.disableOnEntry=&h.port.state; break;
        case 2: h.queue.disableOnExit=&h.port.state; break;
#ifdef ORCHARD_PEER_EARLY_MAC
        case 3: ++h.child.index; break;
        case 4: ++h.child.unit; break;
#else
        case 3: h.child.object=&h.child; h.child.during=[](void *p){ ++static_cast<Ifnet *>(p)->index; }; break;
        case 4: h.child.object=&h.child; h.child.during=[](void *p){ ++static_cast<Ifnet *>(p)->unit; }; break;
#endif
        case 5: h.queue.disableOnEntry=&h.port.state; break;
        case 6: h.peer.disableInPrepare=&h.port.state; break;
        case 7: h.queue.disableOnExit=&h.port.state; break;
        case 8: h.child.length=5; break;
        case 9: h.queue.fresh=false; break;
        case 10: h.queue.expireOnEntry=true; break;
        case 11: h.queue.expireOnExit=true; break;
        case 12: h.queue.expireOnEntry=true; break;
        case 13: h.peer.expireInPrepare=true; break;
        case 14: h.queue.expireOnExit=true; break;
        }
        const auto before=h.step;
        const bool advanced=h.advance();
        const bool prepared=i==6 || i==7 || i==13 || i==14;
        if (advanced || h.step!=before || h.port.published() || h.peer.prepares!=unsigned(prepared) ||
            h.child.changes!=unsigned(earlyAddress || i==3 || i==4 || last)) {
            std::printf("Bind guard failure %u: advanced=%u published=%u prepares=%u changes=%u.\n",
                        i,unsigned(advanced),unsigned(h.port.published()),h.peer.prepares,h.child.changes);
            ++failed;
        }
        h.queue.disableOnEntry=h.queue.disableOnExit=nullptr;
        assert(h.port.quiesce());
        h.port.detachFromDataLinkLayer(0,nullptr);
        assert(h.port.drained() && h.port.leaves==1 && h.peer.finalizes==h.peer.prepares);
        h.blocked();
    }
    if (!failed) std::puts("Bind guard: 15 cancellations, no false publication, each attachment withdrawn once.");
    return !failed;
}
#endif

static void relayCases() {
    for (int inherited=0;inherited<2;++inherited) {
        Harness h;
        h.peer.observed[4]=h.sta.addr[4]=7;
        if (inherited) h.child.addr[4]=7;
        h.bind();
        assert(!h.attach() && h.child.changes==1 && h.port.published());
        h.port.detachFromDataLinkLayer(0,nullptr);
        assert(h.port.drained() && h.peer.finalizes==1);
    }
    for (unsigned i=0;i<12;++i) {
        Harness h;
        h.bind();
        assert(h.advance() && !h.step && !h.queue.actions);
        assert(!h.port.attachToDataLinkLayer(0,nullptr));
        assert(h.advance() && !h.step && !h.queue.actions && !h.port.leaves);
        h.port.state=kIONetworkInterfaceRegisteredState;
        assert(h.advance() && h.step==1 && h.child.changes==unsigned(earlyAddress));
        if (i==0) h.peer.confirmed=false;
        else {
            assert(h.advance() && h.step==2 && h.child.changes==1 && !h.peer.prepares);
            switch (i) {
            case 1: h.peer.observed[4]=h.sta.addr[4]=7; break;
            case 2: ++h.sta.index; break;
            case 3: ++h.child.index; break;
            case 4: ++h.child.unit; break;
            case 5: h.port.state=0; break;
            case 6: h.port.state|=kIONetworkInterfaceDisabledState; break;
            case 7: h.child.flags|=IFF_UP; break;
            case 8: h.peer.confirmed=false; break;
            case 9: h.child.addr[3]^=1; break;
            case 10: assert(h.port.quiesce()); break;
            case 11: h.step=1; break;
            }
        }
        assert(!h.advance() && !h.port.published() && !h.peer.prepares && !h.port.leaves);
        assert(h.port.quiesce());
        h.port.detachFromDataLinkLayer(0,nullptr);
        assert(h.port.drained() && h.port.leaves==1 && h.child.changes==unsigned(earlyAddress || i!=0));
        assert(!h.advance());
    }
    puts("Relay: registration precedes bind, two verified private addresses, 12 interrupted turns.");
}
#endif

#ifdef ORCHARD_PEER_INTENT
static void earlyUp() {
    for (unsigned i=0;i<=14;++i) {
        Harness h;
        h.bind();
        assert(!h.attach() && h.port.published());
        auto flags=[&] { return h.port.performCommand(&h.card,SIOCSIFFLAGS,&h.child,nullptr); };
        auto resume=[&] { OrchardPeerOwner::resume(h.port); };
        bool valid=true;
        h.peer.ops.host=&valid;
        h.peer.ops.paired=[](void *v,const orchard_peer_registration &) { return *static_cast<bool *>(v); };
        h.peer.ops.output=[](void *,const orchard_peer_registration &,mbuf_t) { return true; };
        h.child.flags|=IFF_UP;
        if (i!=1) assert(flags()==ENXIO);
        resume();
        h.blocked();
        assert(!(h.child.flags&IFF_RUNNING));
        if (i==2) {
            h.child.flags&=~IFF_UP;
            assert(!flags());
            h.child.flags|=IFF_UP;
        }
        OrchardPeerOwner::allow(h.port);
        h.queue.gated=true;
        resume();
        assert(!(h.child.flags&IFF_RUNNING));
        h.queue.gated=false;
        Ifnet swap=h.child;
        switch (i) {
        case 3: valid=false; break;
        case 4: ++h.child.index; break;
        case 5: ++h.child.unit; break;
        case 6: ++h.child.addr[5]; break;
        case 7: h.child.flags|=IFF_PROMISC; break;
        case 8: h.child.flags&=~IFF_MULTICAST; break;
        case 9: h.child.extra=0; break;
        case 10: h.child.noWrite=true; break;
        case 11: h.port.fn=&swap; break;
        case 12: h.child.flags&=~IFF_UP; break;
        case 13: h.child.object=&h;
            h.child.during=[](void *v) {
                auto &a=*static_cast<Harness *>(v);
                a.child.during=nullptr;
                assert(a.port.performCommand(&a.card,SIOCSIFFLAGS,&a.child,nullptr)==EBUSY);
            }; break;
        case 14: h.child.ignore=true; break;
        }
        resume();
        assert(bool(h.child.flags&IFF_RUNNING)==(i==0) && !(swap.flags&IFF_RUNNING));
        if (i) {
            h.port.fn=&h.child;
            h.child=swap;
            valid=true;
            resume();
            assert(!(h.child.flags&IFF_RUNNING));
            h.blocked();
        } else {
            resume();
            unsigned packet=0;
            assert((h.port.target->*h.port.action)(&packet,nullptr)==kIOReturnOutputSuccess && packet==1);
        }
        h.child.flags&=~IFF_UP;
        assert(!flags() && !(h.child.flags&IFF_RUNNING) && !h.sta.flags);
        h.port.detachFromDataLinkLayer(0,nullptr);
        assert(h.port.drained());
    }
    puts("Peer UP: one deferred request completed after admission, 14 invalid or superseded requests stayed down.");
}
#endif

int main() {
#ifdef ORCHARD_PEER_INTENT
    earlyUp();
#endif
#ifdef ORCHARD_PEER_REPLY_TEST
    inputResponse();
#ifdef ORCHARD_PEER_REPLY
    for (unsigned i=0;i<64;++i) detachDuringInput();
    puts("Inbound turn: 64 final detaches waited, no duplicate delivery or output after closure.");
#endif
#endif
#ifdef ORCHARD_PEER_BIND_GUARD
#if defined(ORCHARD_PEER_EARLY_MAC) || defined(ORCHARD_PEER_MAC_TEST)
    if (!addressCallback()) return 12;
#endif
#ifdef ORCHARD_PEER_EARLY_MAC
    interruptedAddress();
    replacedAddress();
#endif
    if (!bindGuardCases()) return 8;
    if (!detachAcrossBind()) return 9;
#ifdef ORCHARD_PEER_TRY_PUBLISH
    busyBind();
#endif
    if (!withdrawalIdentity()) return 10;
#if defined(ORCHARD_PEER_CHILD_ID) || defined(ORCHARD_PEER_REPLACEMENT_TEST)
    if (!bindReplacement()) return 11;
#endif
    bindIdentity();
#endif
#ifdef ORCHARD_PEER_RELAY
    relayCases();
#endif
#ifdef ORCHARD_PEER_REPLY
    constexpr unsigned allocations=2;
#else
    constexpr unsigned allocations=1;
#endif
    for (unsigned i=1;i<=allocations;++i) {
        {
            Harness h;
            refuseNthMutex=i;
            assert(!h.configure() && !refuseNthMutex && liveMutexes==i-1);
#ifdef ORCHARD_PEER_REPLY
            assert(!h.configure() && liveMutexes==i-1 && !OrchardPeerOwner::deliveryFree(h.port));
#endif
        }
        assert(!liveMutexes);
    }
    for (unsigned i=0;i<64;++i) concurrentDetach();
    printf("Peer BSD: 64 concurrent output and final detach handoffs; %u allocation failures.\n",allocations);
    check_group_list();
    check_group_port();
    for (unsigned i=0;i<19;++i) {
        Harness h;
        h.bind();
        assert(!h.attach());
        OrchardPeerOwner::allow(h.port);
        bool registered=true;
        h.peer.ops.host=&registered;
        h.peer.ops.paired=[](void *c,const orchard_peer_registration &) { return *static_cast<bool *>(c); };
        h.peer.ops.output=[](void *,const orchard_peer_registration &,mbuf_t) { assert(false); return false; };
        h.child.flags|=IFF_UP;
        auto ctrl=&h.card;
        auto fn=&h.child;
        switch (i) {
        case 0: ctrl=&h.foreign; break;
        case 1: fn=&h.sta; break;
        case 2: h.child.flags|=IFF_PROMISC; break;
        case 3: h.child.flags|=IFF_ALLMULTI; break;
        case 4: ++h.child.unit; break;
        case 5: ++h.child.index; break;
        case 6: h.child.unreadable=true; break;
        case 7: memcpy(h.child.addr,mainMac,6); break;
        case 8: h.child.noWrite=true; break;
        case 9: h.child.ignore=true; break;
        case 10: registered=false; break;
        case 11: h.peer.inactive=true; break;
        case 12: h.station.inactive=true; break;
        case 13: h.child.object=&registered;
            h.child.during=[](void *x) { *static_cast<bool *>(x)=false; }; break;
        case 14: h.child.object=&h;
            h.child.during=[](void *x) {
                auto &a=*static_cast<Harness *>(x);
                assert(a.port.performCommand(&a.card,SIOCSIFFLAGS,&a.child,nullptr)==EBUSY);
            }; break;
        case 15: h.child.object=&h;
            h.child.during=[](void *x) { assert(!static_cast<Harness *>(x)->port.quiesce()); }; break;
        case 16: h.port.fn=&h.sta; fn=&h.sta; break;
        case 17: h.child.flags&=~IFF_MULTICAST; break;
        case 18: h.child.object=&h.child;
            h.child.during=[](void *x) { static_cast<Ifnet *>(x)->flags&=~IFF_MULTICAST; }; break;
        }
        assert(h.port.performCommand(ctrl,SIOCSIFFLAGS,fn,nullptr));
        h.child.during=nullptr;
        h.port.fn=&h.child;
        h.child.flags=IFF_UP|IFF_RUNNING|IFF_MULTICAST; // flags alone cannot substitute for admission
        h.blocked();
        assert(!h.sta.flags);
        h.child.flags=0;
        h.port.detachFromDataLinkLayer(0,nullptr);
        assert(h.port.drained());
    }
    for (unsigned i=0;i<4;++i) {
        Harness h;
        h.bind();
        if (i&1) memcpy(h.child.addr,otherMac,6);
        h.child.unit=i?7:0;
        assert(!h.attach() && h.port.published());
        assert(!h.port.drained());
        assert(h.port.getProvider()==&h.peer && h.child.changes==1-(i&1));
        assert(h.peer.network==&h.child && h.peer.prepares==1 && h.peer.calls==3);
        assert(h.port.attachToDataLinkLayer(0,nullptr) && h.port.joins==1);
        h.blocked();
        unsigned sent=0;
        h.peer.ops.host=&sent;
        h.peer.ops.paired=[](void *,const orchard_peer_registration &) { return true; };
        h.peer.ops.output=[](void *ctx,const orchard_peer_registration &r,mbuf_t p) {
            assert(p && !*p && !memcmp(r.local[1],otherMac,6));
            return ++*static_cast<unsigned *>(ctx)==1;
        };
        h.child.flags|=IFF_UP;
        h.blocked();
        assert(h.port.performCommand(&h.card,SIOCSIFFLAGS,&h.child,nullptr)==ENXIO);
        h.child.flags=IFF_MULTICAST;
        OrchardPeerOwner::allow(h.port);
        h.blocked();
        assert(!sent);
        h.child.flags|=IFF_UP;
        h.blocked();
        assert(!h.port.performCommand(&h.card,SIOCSIFFLAGS,&h.child,nullptr));
        assert(h.child.flags==(IFF_UP|IFF_RUNNING|IFF_MULTICAST));
#ifdef ORCHARD_PEER_SUBTYPE
        for (unsigned bit=17;bit<=20;++bit) {
            h.child.extra=h.peer.appleMask&~(1u<<bit);
            h.blocked();
            assert(!sent);
        }
        h.child.extra=h.peer.appleMask;
#endif
        h.child.flags&=~IFF_MULTICAST;
        h.blocked();
        assert(!sent);
        h.child.flags|=IFF_MULTICAST;
        unsigned packet=0;
        assert((h.port.target->*h.port.action)(&packet,nullptr)==kIOReturnOutputSuccess);
        assert(packet==1 && sent==1);
        h.blocked();
        assert(sent==2);
        h.child.flags&=~IFF_UP;
        assert(!h.port.performCommand(&h.card,SIOCSIFFLAGS,&h.child,nullptr));
        assert(h.child.flags==IFF_MULTICAST && !h.sta.flags && !h.sta.changes);
        h.blocked();
        h.peer.valid=false;
        if (i==1) {
            h.queue.gated=true;
            h.port.detachFromDataLinkLayer(0,nullptr);
            assert(!h.port.leaves && !h.port.drained() && !h.port.published());
            assert(h.port.quiesce() && !h.peer.network && !h.port.drained());
            h.queue.gated=false;
        }
        if (i==2) h.queue.refuse=h.queue.actions+1;
        if (i==3) h.peer.hold=true;
        if (i>=2) {
            assert(!h.port.quiesce() && h.peer.network==&h.child && !h.port.published());
            assert(!h.port.leaves && h.port.getProvider()==&h.peer);
            h.peer.hold=false;
        }
        h.port.detachFromDataLinkLayer(0,nullptr);
        assert(h.port.drained());
        h.port.detachFromDataLinkLayer(0,nullptr);
        assert(!h.peer.network && !h.port.published() && h.port.getProvider()==&h.card);
        assert(h.port.leaves==1 && h.peer.finalizes==(i==3?2u:1u));
        assert(h.port.quiesce() && !h.port.initIfnetParams(nullptr));
    }
    for (unsigned i=0;i<8;++i) {
        Harness h;
        switch (i) {
        case 0: h.station.inactive=true; break;
        case 1: h.peer.inactive=true; break;
        case 2: h.station.role=6; break;
        case 3: h.station.card=&h.foreign; break;
        case 4: h.station.network=nullptr; break;
        case 5: h.peer.valid=false; break;
        case 6: h.port.fail=1; break;
        case 7: h.port.fail=2; break;
        }
        assert(!h.configure());
    }
#ifdef ORCHARD_PEER_SUBTYPE
    for (bool close:{false,true}) {
        Harness h;
        h.bind();
        if (close) h.port.duringType=[](IOEthernetInterface *p) {
            assert(!static_cast<OrchardPeerPort *>(p)->quiesce());
        };
        else h.port.rejectType=true;
        for (unsigned i=0;i<2;++i)
            assert(h.port.attachToDataLinkLayer(0,nullptr)==kIOReturnNotReady);
        assert(h.port.selections==1 && !h.port.joins && !h.port.leaves && !h.port.published());
        assert(!h.peer.network && !h.peer.finalizes && !h.child.changes);
        assert(h.port.quiesce() && h.port.drained());
        h.blocked();
    }
    for (unsigned i=0;i<16;++i) {
        Harness h;
        h.bind();
        h.peer.appleMask=i==15 ? ~UInt32(0) : (i<<17)|0x200000;
        assert(h.attach()==kIOReturnNotReady);
        assert(h.peer.prepares==1 && h.peer.finalizes==1 && !h.peer.network);
        assert(!h.sta.extra && h.child.extra==h.peer.appleMask);
        assert(!h.port.published() && h.port.drained() && h.port.leaves==1);
        h.blocked();
    }
    puts("Peer subtype: Wi-Fi before attach, 2 early stops, 16 invalid role masks, 4 live flag losses.");
#endif
    for (unsigned i=0;i<38;++i) {
        Harness h;
        h.bind();
        switch (i) {
        case 0: h.port.baseFailure=true; break;
        case 1: h.port.fn=nullptr; break;
        case 2: h.port.fn=&h.sta; break;
        case 3: h.sta.index=0; break;
        case 4: h.child.index=0; break;
        case 5: h.child.index=h.sta.index; break;
        case 6: h.sta.length=5; break;
        case 7: h.child.length=7; break;
        case 8: h.child.prefix="en"; break;
        case 9: h.child.prefix=nullptr; break;
        case 10: h.child.flags|=IFF_UP; break;
        case 11: h.sta.unreadable=true; break;
        case 12: h.child.unreadable=true; break;
        case 13: h.sta.addr[0]^=2; break;
        case 14: h.child.addr[0]^=2; break;
        case 15: h.child.noWrite=true; break;
        case 16: h.child.ignore=true; break;
        case 17: h.peer.valid=false; break;
        case 18: h.peer.failed=true; break;
        case 19: h.peer.failed=h.peer.partial=true; break;
        case 20: h.peer.stale=true; break;
        case 21: h.peer.up=true; break;
        case 22: h.queue.refuse=1; break;
        case 23: h.queue.refuse=2; break;
        case 24: h.peer.fail=1; break;
        case 25: h.peer.fail=2; break;
        case 26: h.peer.fail=3; break;
        case 27: h.peer.role=1; break;
        case 28: h.station.role=6; break;
        case 29: h.station.card=&h.foreign; break;
        case 30: h.peer.network=&h.sta; break;
        case 31:
            h.child.object=&h;
            h.child.during=[](void *p) {
                auto &a=*static_cast<Harness *>(p);
                assert(!a.queue.gated && !a.port.quiesce());
            };
            break;
        case 32: h.port.inactive=true; break;
        case 33: h.child.flags=0; break;
        case 34: h.child.flags|=IFF_PROMISC; break;
        case 35: h.child.flags|=IFF_ALLMULTI; break;
        case 36: h.child.flags|=IFF_RUNNING; break;
        case 37: h.peer.loseGroup=true; break;
        }
        assert(h.attach() && !h.port.published());
        assert(h.port.joins==1 && h.port.leaves==(i?1u:0u));
        assert(h.peer.network==(i==30 ? &h.sta : nullptr));
        assert(h.peer.finalizes==unsigned((i>=19 && i<=21)||i==37));
        assert(h.port.quiesce() && h.port.drained() && h.port.attachToDataLinkLayer(0,nullptr));
        h.blocked();
    }
    puts("Peer BSD: 4 lifetimes, 19 rejected flag changes, 8 initialization and 38 attach failures, no station output. Host only.");
}
