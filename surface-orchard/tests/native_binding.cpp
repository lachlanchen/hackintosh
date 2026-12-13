// SPDX-License-Identifier: GPL-2.0-only
// Compile the real controller/port handshake with deterministic IOKit failures.
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

using IOReturn=int;
using IOOptionBits=unsigned;
using UInt8=uint8_t;
constexpr int kIOReturnSuccess=0,kIOReturnNotReady=-1,IFNAMSIZ=16;
constexpr int kIOInterfaceUnit=1,kIOInterfaceNamePrefix=2,kIOMACAddress=3;
struct IOEthernetAddress { uint8_t bytes[6]; };
struct FakeNet { const char *name="en"; };
static FakeNet original,other;
const char *ifnet_name(FakeNet *f) { return f->name; }
unsigned ifnet_unit(FakeNet *) { return 7; }
enum Fault {
    ok, noWorker, stopping, noPlan, noStation, noAttach, noBind, noPort, noInit, noReg,
    wrongRole, noNet, noEther, allocA, allocB, stopBeforeStart, noStart, stopWhileStarting,
    queueMissing, queueChanged, internalThread, subtype, bsdFailure, gateFail, noIfnet, noController,
    noQueue, wrongGate, internalGate, stopped, otherController, stopAtGate, inUse, noName,
    badName, noMac, builtin, name, unit, prefix, mac, prepareFailed, partial, noBinding,
    wrongBinding, stopAfterPrepare, shutdownAfterPrepare, onlineFailure, stopDuringOnline,
    lostMarker, replaced, alreadyFinalized, inGateDetach
};
static Fault fault;
static unsigned objects, blocks, posting, shutdowns, started, bound, attached, ports, active;
static unsigned allocations, properties, finalized, published;
static bool halting;

static void *IOMalloc(size_t size) {
    ++allocations;
    if ((fault==allocA && allocations==1) || (fault==allocB && allocations==2)) return nullptr;
    ++blocks;
    return std::calloc(1,size);
}
static void IOFree(void *p,size_t) { assert(p && blocks); --blocks; std::free(p); }

struct OSObject {
    unsigned refs=1;
    OSObject() { ++objects; }
    virtual ~OSObject() { assert(objects); --objects; }
    void retain() { ++refs; }
    virtual void free() { delete this; }
    void release() { assert(refs); if (!--refs) free(); }
};
#define OSDynamicCast(T,o) dynamic_cast<T *>(o)
#define OSSafeReleaseNULL(v) do { if (v) { (v)->release(); (v)=nullptr; } } while (0)
struct IOService : OSObject {
    bool ready=false;
    bool setProperty(const char *key, bool value) {
        assert(!strcmp(key,"OrchardStationReady") && value && !ready && posting==1);
        ready=fault!=lostMarker;
        return ready;
    }
    void removeProperty(const char *key) { assert(!strcmp(key,"OrchardStationReady")); ready=false; }
    virtual IOService *getProvider() const { return nullptr; }
    template<typename... T> bool setProperty(T...) { return fault!=unsigned(builtin)+properties++; }
};
struct Queue {
    bool held=false;
    bool inGate() const { return held; }
    bool onThread() const { return fault==internalThread || (fault==internalGate && held); }
    template<typename F> IOReturn runAction(F fn, OSObject *owner,void *a,void *b,void *c,void *d) {
        assert(!held);
        if (fault==gateFail) return -4;
        held=fault!=wrongGate;
        if (fault==stopAtGate) halting=true;
        auto result=fn(owner,a,b,c,d);
        held=false;
        return result;
    }
};
struct IONetworkInterface : IOService {};
struct IONetworkController : IOService {
    virtual IONetworkInterface *createInterface()=0;
    bool attachInterface(IONetworkInterface **out,bool now) {
        assert(!now && !*out);
        if (fault==noPort) return false;
        *out=createInterface();
        if (*out) ++ports;
        return *out!=nullptr;
    }
    void detachInterface(IONetworkInterface *,bool) { assert(ports==1); --ports; }
};
struct IOEthernetInterface : IONetworkInterface {
    IONetworkController *controller=nullptr;
    bool init(IONetworkController *c) { controller=c; return fault!=noInit; }
    IOService *getProvider() const override { return controller; }
    IONetworkController *getController() { return active && fault==noController ? nullptr : controller; }
    FakeNet *getIfnet() { return active && fault!=noIfnet ? &original : nullptr; }
    bool setInterfaceSubType(unsigned t) { assert(t==3); return fault!=subtype; }
    virtual IOReturn attachToDataLinkLayer(IOOptionBits,void *) {
        if (fault==bsdFailure) return -2;
        assert(!active); ++active; return 0;
    }
    virtual void detachFromDataLinkLayer(IOOptionBits,void *) { assert(active); --active; }
};
struct IOSkywalkNetworkInterface { struct RegistrationInfo { uint8_t info[0x130]; }; };
struct IOSkywalkEthernetInterface { struct RegistrationInfo { uint8_t info[0x130]; }; };
struct MarvellW8897Controller;
struct OrchardInfra;
struct IO80211Controller : IONetworkController {
    bool attachInterface(OrchardInfra *, IOService *c) {
        assert(c==this && attached==1);
        if (fault==noBind) return false;
        ++bound; return true;
    }
    void detachInterface(OrchardInfra *,bool) { assert(bound==1); --bound; }
};

namespace MarvellW8897MlanHost {
int getPlan(void *,unsigned,unsigned) { return fault==noPlan ? -1 : 1; }
}

struct MarvellW8897Controller final : IO80211Controller {
    Queue queue,alt;
    struct { unsigned channels=0,country=0; } countryPlan;
    int radioState=-1;
    void *fMlanContext=nullptr;
    bool wifiStarted=false,wifiAttached=false,wifiBound=false;
    OrchardInfra *wifi=nullptr;
    bool workersReady() { return fault!=noWorker; }
    bool isCommandProhibited(int) { return halting; }
    IOReturn getHardwareAddress(IOEthernetAddress *) { return fault==noMac ? -1 : 0; }
    Queue *getWorkQueue() {
        if (!active && fault==queueMissing) return nullptr;
        if (active && fault==noQueue) return nullptr;
        return fault==queueChanged ? &alt : &queue;
    }
    bool bindWifi(IONetworkInterface **);
    void detachWifi();
    IONetworkInterface *createInterface() override;
};

struct OrchardInfra final : IOService {
    using Net=IOSkywalkNetworkInterface::RegistrationInfo;
    using Ether=IOSkywalkEthernetInterface::RegistrationInfo;
    struct { Net *fRegistrationInfo=nullptr; } net, *mExpansionData=&net;
    struct { Ether *fRegistrationInfo=nullptr; } ether, *mExpansionData2=&ether;
    bool stopped=false;
    MarvellW8897Controller *card=nullptr;
    Queue *queue=nullptr;
    FakeNet *ifnet=nullptr;
    bool configure(MarvellW8897Controller *c) {
        if (fault==noStation) return false;
        queue=&c->queue;
        stopped=fault==::stopped;
        card=fault==otherController ? nullptr : c;
        if (fault==inUse) ifnet=&other;
        return true;
    }
    void setInterfaceRole(int v) { assert(v==1); }
    void setInterfaceId(int v) { assert(v==1); }
    int getInterfaceRole() { return fault==wrongRole ? 2 : 1; }
    bool attach(IOService *) {
        if (fault==noAttach) return false;
        ++attached; return true;
    }
    void detach(IOService *) { assert(attached==1 && !bound); --attached; }
    bool initRegistrationInfo(Ether *info,int role,size_t size) {
        assert(size==sizeof(*info) && role==1 && ports);
        if (fault==noNet) mExpansionData=nullptr;
        if (fault==noEther) mExpansionData2=nullptr;
        memset(info,0xaa,size);
        return fault!=noReg;
    }
    void deferBSDAttach(bool defer) {
        assert(defer && net.fRegistrationInfo && ether.fRegistrationInfo &&
               !memcmp(net.fRegistrationInfo,ether.fRegistrationInfo,sizeof(Net)));
        if (fault==stopBeforeStart) halting=true;
    }
    bool start(IOService *) {
        if (fault==noStart) return false;
        if (fault==stopWhileStarting) halting=true;
        ++started; return true;
    }
    void stop(IOService *) { assert(started==1 && stopped); --started; }
    void shutdown() { stopped=true; card=nullptr; ++shutdowns; }
    FakeNet *getBSDInterface() { assert(queue->inGate()); return ifnet; }
    IOReturn prepareBSDInterface(FakeNet *fn,int) {
        assert(queue->inGate() && !stopped && !ifnet && fn==&original && properties==5);
        if (fault==prepareFailed) return -7;
        if (fault==noBinding) return 0;
        ifnet=fault==wrongBinding ? &other : fn;
        if (fault==stopAfterPrepare) halting=true;
        if (fault==shutdownAfterPrepare) shutdown();
        return fault==partial ? -3 : 0;
    }
    void finalizeBSDInterface(FakeNet *fn,int) {
        assert(queue->inGate() && fn==&original && ifnet==fn && active && !finalized);
        ++finalized; ifnet=nullptr;
    }
    void registerService() { assert(ifnet==&original && !stopped); ++published; }
    IOReturn online() {
        assert(published==1 && active);
        ++posting;
        if (fault==stopDuringOnline) halting=true;
        return fault==onlineFailure ? -9 : 0;
    }
    ~OrchardInfra() override {
        assert(stopped && !attached && !bound && !started && ifnet!=&original);
        if (net.fRegistrationInfo) IOFree(net.fRegistrationInfo,sizeof(Net));
        if (ether.fRegistrationInfo) IOFree(ether.fRegistrationInfo,sizeof(Ether));
    }
};

struct OrchardPort final : IOEthernetInterface {
    OrchardInfra *wifi=nullptr;
    bool bound=false;
    bool configure(IONetworkController *,OrchardInfra *);
    IOService *getProvider() const override;
    IOReturn attachToDataLinkLayer(IOOptionBits,void *) override;
    void detachFromDataLinkLayer(IOOptionBits,void *) override;
    void free() override;
};

constexpr bool kOSBooleanTrue=true;
#include "NativeBinding.inc"

static void scenario(Fault f) {
    fault=f;
    original.name=f==noName ? nullptr : f==badName ? "awdl" : "en";
    halting=f==stopping;
    shutdowns=allocations=properties=finalized=published=posting=0;
    MarvellW8897Controller c;
    IONetworkInterface *out=nullptr;
    assert(!c.bindWifi(nullptr));
    if (f>=noWorker && f<=stopWhileStarting) {
        assert(!c.bindWifi(&out) && !out && !c.wifi && c.radioState==-1);
        return;
    }
    assert(c.bindWifi(&out) && out && c.wifi && c.radioState==1 && !c.bindWifi(&out));
    auto p=static_cast<OrchardPort *>(out);
    assert(p->getProvider()==&c && p->getController()==&c);
    const auto result=p->attachToDataLinkLayer(0,nullptr);
    if (f==ok || f>=replaced) {
        assert(!result && posting==1 && active && p->ready && p->getProvider()==c.wifi && p->getController()==&c);
        assert(p->attachToDataLinkLayer(0,nullptr)!=0);
        if (f==replaced) c.wifi->ifnet=&other;
        if (f==alreadyFinalized) c.wifi->ifnet=nullptr;
        if (f==inGateDetach) c.queue.held=true;
        c.wifi->shutdown();
        p->detachFromDataLinkLayer(0,nullptr);
        assert(finalized==(f==ok || f==inGateDetach));
    } else if (f>=onlineFailure && f<=lostMarker) {
        assert(result && published==1 && posting==1 && finalized==1 && !p->bound);
        if (f==onlineFailure) assert(result==-9);
    } else {
        assert(result && !published && !posting);
        assert(finalized==(f==partial || f==stopAfterPrepare || f==shutdownAfterPrepare));
    }
    assert(!active && !p->ready && p->getProvider()==&c);
    c.IONetworkController::detachInterface(out,false);
    c.detachWifi();
    assert(!c.wifi && c.radioState==-1 && shutdowns && objects==3);
    out->release();
}

int main() {
    for (int f=ok; f<=inGateDetach; ++f) {
        scenario(static_cast<Fault>(f));
        assert(!objects && !blocks && !started && !bound && !attached && !ports && !active);
    }
    printf("PASS: %d station/port lifecycles, exact provider, gated prepare/finalize, no leaks\n",inGateDetach+1);
}
