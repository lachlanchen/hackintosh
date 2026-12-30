// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#ifdef KERNEL
#error "Host-only controller lifetime fixture"
#endif
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <new>
#include "PeerRegistration.h"
#ifdef ORCHARD_PEER_BIND_GUARD
#include "PeerBindCheck.hpp"
#endif
#ifdef ORCHARD_PEER_STANDBY
#include "PeerStandby.h"
#endif
#include "PeerCapability.hpp"
#include "PeerGroups.h"
#include "PeerCall.hpp"

using IOReturn=int;
enum { kIOReturnSuccess=0,kIOReturnNotReady=1,kIOReturnBadArgument=2,kIOReturnUnsupported=3,
       APPLE80211_VIF_AWDL=6,gIOServicePlane=1 };
enum { APPLE80211_VERSION=1,APPLE80211_CAP_AES_CCM=3,APPLE80211_CAP_WPA2=14 };
struct apple80211_capability_data {
    uint32_t version;
    uint8_t capabilities[19];
};
struct apple80211_virt_if_create_data {
    uint32_t version;
    uint8_t mac[6];
    uint16_t unk1;
    uint32_t role;
    char bsd_name[16];
};
#include "PeerCreate.hpp"
#ifdef ORCHARD_PEER_IDLE_QUERY
struct apple80211_awdl_sync_enabled {
    uint32_t version,unk1,enabled;
} __attribute__((packed));
#endif
#ifdef ORCHARD_PEER_SETUP
#include "PeerSetupRecords.h"
struct apple80211_awdl_sync_channel_sequence { uint32_t version; uint8_t raw[396]; } __attribute__((packed));
struct apple80211_awdl_bssid { uint32_t version; uint8_t bssid[6],unk_mac[6]; } __attribute__((packed));
struct apple80211_awdl_cap { uint32_t version; uint8_t cap; } __attribute__((packed));
struct apple80211_awdl_election_id { uint32_t version,election_id; } __attribute__((packed));
struct apple80211_awdl_master_channel { uint32_t version,master_channel; } __attribute__((packed));
struct apple80211_awdl_presence_mode { uint32_t version,mode; } __attribute__((packed));
#include "PeerSetup.hpp"
#endif
#include "peer_protocol_fixture.hpp"
#include "PeerGetters.hpp"
#include "PeerInvoke.hpp"
#include "PeerTemplate.hpp"

static unsigned fault,blocks,allocated,objects;
static uint64_t stationID=1,peerID=2;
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

#ifdef ORCHARD_PUMP_TEST
#include "peer_thread_call.inc"
#endif
struct TestService {
    unsigned refs=1;
    bool inactive=false;
    TestService() { ++objects; }
    virtual ~TestService() { assert(objects); --objects; }
    void retain() { assert(refs); ++refs; }
    void release() { assert(refs); if (!--refs) { free(); delete this; } }
    virtual void free() {}
    bool isInactive() const { return inactive; }
    virtual bool terminate(unsigned) { inactive=true; return true; }
#ifdef ORCHARD_PUMP_TEST
    TestService *provider=nullptr;
#ifdef ORCHARD_PEER_POLICY
    virtual IOReturn setProperties(TestService *) { return kIOReturnUnsupported; }
#endif
    unsigned notifications=0,lastOptions=0;
    bool init() { return pumpFault!=1; }
    bool attach(TestService *p) {
        if (pumpFault==4) return false;
        provider=p;
        return true;
    }
    bool start(TestService *p) { assert(p==provider); return pumpFault!=5; }
    void detach(TestService *p) { assert(p==provider); provider=nullptr; }
    TestService *getProvider() { return provider; }
    virtual bool requestTerminate(TestService *p,IOOptionBits opts) {
        assert(p==provider);
        return terminate(opts);
    }
    virtual bool willTerminate(TestService *p,IOOptionBits) { return p==provider; }
    virtual bool didTerminate(TestService *p,IOOptionBits opts,bool *defer) {
        assert(p==provider && !*defer);
        lastOptions=opts;
        ++notifications;
        return true;
    }
#endif
};
using OSObject=TestService;
#ifdef ORCHARD_PEER_ADMISSION
struct IOCommandGate;
#endif
struct IO80211WorkQueue {
    bool gate=true,thread=false;
#ifdef ORCHARD_PEER_ADMISSION
    unsigned blocked=0,attempts=0;
    bool noSource=false,disabled=false;
    IOCommandGate *source=nullptr;
    IOReturn addEventSource(IOCommandGate *);
    IOReturn removeEventSource(IOCommandGate *);
#endif
#ifdef ORCHARD_PUMP_TEST
    void *gateContext=nullptr;
    void (*beforeEntry)(void *)=nullptr;
#endif
    unsigned calls=0,interrupt=0;
    unsigned refs=1;
    void retain() { assert(refs); ++refs; }
    void release() { assert(refs>1); --refs; }
    bool inGate() const { return gate; }
    bool onThread() const { return thread; }
    using Action=IOReturn (*)(OSObject *,void *,void *,void *,void *);
    IOReturn runAction(Action fn,OSObject *obj,void *a,void *b,void *c,void *d) {
        assert(!thread && !gate && fn && obj && a && !b && !c && !d);
        ++calls;
        if (interrupt==1) return kIOReturnNotReady;
        if (interrupt==2) return kIOReturnSuccess;
        gate=interrupt!=3;
#ifdef ORCHARD_PUMP_TEST
        if (auto event=beforeEntry) {
            beforeEntry=nullptr;
            event(gateContext);
        }
#endif
        auto rc=fn(interrupt==4 ? nullptr : obj,a,b,c,d);
        if (interrupt==5) assert(fn(obj,a,b,c,d)!=kIOReturnSuccess);
        gate=false;
        return interrupt==6 ? kIOReturnNotReady : rc;
    }
};
using IOWorkLoop=IO80211WorkQueue;
#ifdef ORCHARD_PEER_ADMISSION
#include "peer_entry_fixture.inc"
#endif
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
        assert(get(*out));
        if (!*out) return false;
        IONetworkInterface *again=nullptr;
        assert(get(again) && !again);
        if (fault==13) { OSSafeReleaseNULL(*out); return false; }
        client=*out;
        client->parent=true;
        if (fault==14 || fault==16) abortOffer();
        return true;
    }
    void detachInterface(IONetworkInterface *p,bool synchronous) {
        assert(!synchronous && !terminations && p==client);
        ++terminations;
    }
};
struct IO80211Controller: IONetworkController {
#ifdef ORCHARD_CONTROLLER_PEER
    struct {
        TestService *current=nullptr;
        bool reject=false,hold=false;
        unsigned sets=0,clears=0;
    } reference;
#endif
    IO80211WorkQueue work;
    IOWorkLoop network{false,false},irq{false,false};
    IOWorkLoop *fMlanWorkLoop=&irq;
    IOWorkLoop *getWorkLoop() { return &network; }
    bool prohibited=false;
    IO80211WorkQueue *getWorkQueue() { return &work; }
    bool isCommandProhibited(unsigned n) const { assert(!n); return prohibited; }
};
struct IO80211SkywalkInterface: TestService {
    IO80211Controller *controller=nullptr;
#ifdef ORCHARD_PEER_STANDBY
    uint8_t mac[6]{},activeMac[6]{},bsdMac[6]{};
    struct { uint32_t writes=0,verified=0,faults=0; } joins;
    bool stopped=false,published=true;
#include "PeerStationMatch.inc"
    void stationAddress(const uint8_t *address,bool original) {
        if (original) memcpy(mac,address,6);
        else { ++joins.writes; ++joins.verified; }
        memcpy(activeMac,address,6);
        memcpy(bsdMac,address,6);
    }
#endif
    bool bsd=true;
    unsigned role=1;
    auto getController() const { return controller; }
    auto getInterfaceRole() const { return role; }
    bool getBSDInterface() const { return bsd; }
    IOReturn setVIRTUAL_IF_CREATE(apple80211_virt_if_create_data *);
};
struct Registration {
    struct RegistrationInfo { uint8_t bytes[0x130]; };
    RegistrationInfo *fRegistrationInfo=nullptr;
    ~Registration() { if (fRegistrationInfo) IOFree(fRegistrationInfo,sizeof(RegistrationInfo)); }
};
using IOSkywalkEthernetInterface=Registration;
using IOSkywalkNetworkInterface=Registration;
namespace MarvellW8897MlanHost { struct Context; }
struct TestMbuf;
using mbuf_t=TestMbuf *;
struct OrchardPeerCallbacks {
    bool (*current)(IO80211Controller *,const orchard_peer_registration &);
    OrchardPeerCall *call;
    MarvellW8897MlanHost::Context *host=nullptr;
    bool (*reply)(MarvellW8897MlanHost::Context *,const orchard_peer_registration &,orchard_sync_key,
                  uint64_t &,orchard_sync_request *)=nullptr;
    bool (*change)(MarvellW8897MlanHost::Context *,const orchard_peer_registration &,
                   bool,uint64_t &,const orchard_sync_request *)=nullptr;
    bool (*output)(MarvellW8897MlanHost::Context *,const orchard_peer_registration &,mbuf_t)=nullptr;
    bool (*paired)(MarvellW8897MlanHost::Context *,const orchard_peer_registration &)=nullptr;
    bool (*groups)(MarvellW8897MlanHost::Context *,const orchard_peer_registration &,
                   const orchard_groups *,uint64_t &)=nullptr;
#ifdef ORCHARD_PEER_STANDBY
    bool (*standby)(IO80211Controller *,const orchard_peer_standby &,orchard_peer_standby *)=nullptr;
#ifdef ORCHARD_PEER_IDLE_QUERY
    bool (*idle)(IO80211Controller *,IO80211SkywalkInterface *,uint32_t)=nullptr;
#ifdef ORCHARD_PEER_FOLLOW
    bool (*selectPeer)(MarvellW8897MlanHost::Context *,const orchard_peer_registration &,
                       const orchard_follow_plan *)=nullptr;
#ifdef ORCHARD_PEER_REPEAT
    decltype(selectPeer) repeatPeer=nullptr;
#endif
#endif
#endif
#endif
};
class OrchardPeerInterface: public IO80211SkywalkInterface,
                            public OrchardPeerTiming<IO80211AWDLProtocol,OrchardPeerInterface> {
public:
    OrchardPeerCall *calls=nullptr;
    orchard_sync_request wanted{};
    unsigned writes=0,reads=0;
    bool pretend=false,revoke=false;
    OrchardPeerTemplate syncTemplate;
    OrchardPeerIndication indication;
    void clearTemplates() { syncTemplate.clear(); indication.clear(); }
    unsigned indicationFault=0,indicationBlocked=0,lastCommand=0;
    bool indicationAllowed(unsigned command) {
        return (command==149 || command==225) && command!=indicationBlocked && templateAllowed();
    }
    bool indicationEmpty() const {
        const OrchardPeerIndication::Payload empty{};
        return indication.stage==OrchardPeerIndication::Stage::empty &&
            !indication.header.payload && !indication.header.length &&
            !memcmp(&empty,&indication.saved,sizeof(empty));
    }
    IOReturn applyIndication(apple80211_awdl_oob_request *p,unsigned command) {
        if (!queue || !queue->inGate()) return kIOReturnNotReady;
        lastCommand=command;
        if (pretend) return kIOReturnSuccess;
        if (indicationFault==1) command=command==225 ? 149 : 225;
        if (indicationFault==2) p=nullptr;
        if (indicationFault==3) p=reinterpret_cast<apple80211_awdl_oob_request *>(this);
        if (indicationFault>=16) {
            auto i=indicationFault-16;
            assert(i<sizeof(indication.header));
            reinterpret_cast<unsigned char *>(&indication.header)[i]^=1;
        }
        const bool ok=indication.consume(p,[this,p,command] {
            if (indicationFault==4) assert(!indication.consume(p,[]{ return true; }));
            return indication.saved.command==command && indicationAllowed(command);
        });
        if (indicationFault==5) indication.saved.bytes[3]^=1;
        if (indicationFault==6) ++indication.header.offsetUs;
        if (indicationFault==7) now+=100000000;
        if (indicationFault==8) assert(!indication.consume(p,[]{ return true; }));
        if (indicationFault==9) indication.saved.command=0;
        if (indicationFault==10) ++indication.saved.context[5];
        if (replaceOnReturn) ++*replaceOnReturn;
        return ok && indicationFault!=11 ? kIOReturnSuccess : kIOReturnNotReady;
    }
    IOReturn setAWDL_OOB_REQUEST(apple80211_awdl_oob_request *p) {
        return applyIndication(p,149);
    }
    IOReturn setAWDL_OOB_AUTO_REQUEST(apple80211_awdl_oob_request *p) {
        return applyIndication(p,225);
    }
    bool templateBlocked=false;
    unsigned templateFault=0;
    bool templateAllowed() {
        return !closed && !templateBlocked && ops.current && ops.current(controller,binding);
    }
    IOReturn setAWDL_SYNC_FRAME_TEMPLATE(apple80211_awdl_sync_frame_template *p) {
        if (!queue || !queue->inGate()) return kIOReturnNotReady;
        if (pretend) return kIOReturnSuccess;
        if (templateFault==1) ++syncTemplate.header.version;
        if (templateFault==2) --syncTemplate.header.length;
        if (templateFault==3) syncTemplate.header.payload=nullptr;
        if (templateFault==4) ++syncTemplate.header.payload;
        if (templateFault==5) p=nullptr;
        if (templateFault==6) p=reinterpret_cast<apple80211_awdl_sync_frame_template *>(this);
        const auto ok=syncTemplate.consume(p,[this,p] {
            if (templateFault==7) assert(!syncTemplate.consume(p,[]{ return true; }));
            return templateAllowed();
        });
        if (templateFault==8) syncTemplate.saved.bytes[3]^=1;
        if (templateFault==9) ++syncTemplate.header.length;
        if (templateFault==10) now+=100000000;
        if (templateFault==11) assert(!syncTemplate.consume(p,[]{ return true; }));
        if (replaceOnReturn) ++*replaceOnReturn;
        return ok && templateFault!=12 ? kIOReturnSuccess : kIOReturnNotReady;
    }
    bool templateEmpty() const {
        const OrchardPeerTemplate::Payload empty{};
        return syncTemplate.stage==OrchardPeerTemplate::Stage::empty &&
            !syncTemplate.header.payload && !syncTemplate.header.length &&
            !memcmp(&empty,&syncTemplate.saved,sizeof(empty));
    }
    uint64_t *replaceOnReturn=nullptr;
    uint64_t expected=0;
    bool matchesEnvelope(orchard_sync_key field,const void *p,unsigned n,OrchardPeerCall::Receipt &proof) {
        return calls->match(controller,binding,OrchardPeerCall::Use::confirm,field,p,n,proof);
    }
    bool matchesOutput(orchard_sync_key field,void *p,unsigned n,OrchardPeerCall::Receipt &proof) {
        return calls->match(controller,binding,OrchardPeerCall::Use::reply,field,p,n,proof);
    }
    OrchardPeerCallbacks ops{};
    IO80211WorkQueue *queue=nullptr;
    bool permitted(orchard_sync_key key) {
        return orchard_sync_size(key) && queue && queue->inGate() && !closed &&
            ops.current && ops.current(controller,binding);
    }
    IOReturn commitSync(const orchard_sync_request &,const OrchardPeerCall::Receipt &);
    bool readSync(orchard_sync_key,uint64_t &,orchard_sync_request *);
    IOReturn invokeTiming(orchard_sync_request &r,bool write) {
        assert(controller->work.gate && !(reinterpret_cast<uintptr_t>(r.bytes)&7));
        if (pretend) return kIOReturnSuccess;
        const auto status=orchard_peer_invoke(*this,r.key,r.bytes,write);
        if (status==kIOReturnSuccess && replaceOnReturn) ++*replaceOnReturn;
        return status;
    }
    Registration first,second;
    Registration *mExpansionData=fault==5 ? nullptr : &first;
    Registration *mExpansionData2=fault==6 ? nullptr : &second;
    bool attached=false,defer=false,started=false,closed=false;
    IO80211Controller *providerCard=nullptr;
    inline static IO80211Controller *otherCard=nullptr;
    unsigned unit=8;
    orchard_peer_registration binding{};
#ifdef ORCHARD_PEER_STANDBY
    orchard_peer_standby standby{};
#ifdef ORCHARD_PEER_IDLE_QUERY
    int setupBlocked=0;
    bool namedIdle(int command=117,uint32_t events=0) {
        return queue && queue->inGate() && controller && !closed && command!=setupBlocked &&
            ops.idle && ops.idle(controller,this,events);
    }
#ifdef ORCHARD_PEER_SETUP
    friend class OrchardPeerTiming<IO80211AWDLProtocol,OrchardPeerInterface>;
    friend class OrchardPeerSetters<IO80211AWDLProtocol,OrchardPeerInterface>;
    const uint8_t *portAddress(unsigned n) const { return standby.adapter ? standby.local[n] : binding.local[n]; }
#include "PeerSetupMethods.inc"
    bool configured() const { return setup.configured(); }
#endif
#endif
    bool configureStandby(IO80211Controller *c,const orchard_peer_standby &s,OrchardPeerCallbacks callbacks) {
        assert(!binding.adapter && callbacks.standby && callbacks.standby(c,s,nullptr));
        standby=s;
        return configure(c,{},callbacks);
    }
#endif
    bool configure(IO80211Controller *c,const orchard_peer_registration &r,OrchardPeerCallbacks callbacks) {
        assert(c->work.gate && !controller && callbacks.host && callbacks.reply && callbacks.change);
        calls=callbacks.call;
        ops=callbacks;
        queue=c->getWorkQueue();
        binding=r;
        // 24G720 records the controller in Skywalk::start, not init.
        providerCard=c;
        role=6;
        bsd=false;
        return fault!=2;
    }
    bool attach(IO80211Controller *c) { assert(providerCard==c && !controller); return attached=(fault!=3); }
    bool initRegistrationInfo(Registration::RegistrationInfo *r,int version,unsigned size) {
        assert(attached && !controller && providerCard->work.gate && version==1 && size==sizeof(*r));
        r->bytes[0]=82;
        return fault!=4;
    }
    void deferBSDAttach(bool enabled) { assert(enabled); defer=true; }
    bool start(IO80211Controller *c) {
        assert(c==providerCard && !controller && defer && first.fRegistrationInfo!=second.fRegistrationInfo);
        assert(first.fRegistrationInfo->bytes[0]==82 && second.fRegistrationInfo->bytes[0]==82);
        if (fault!=9 && fault!=23) controller=c;
        if (fault==24) role=1;
        if (fault==25) { assert(otherCard && otherCard!=c); controller=otherCard; }
        return started=(fault!=9);
    }
    bool inspect(IO80211SkywalkInterface *station,orchard::wifi::PeerPortReport &r) {
        assert(controller->work.gate && started && attached && !closed);
        if (!bsd || station->controller!=controller) return false;
        r.station=stationID; r.peer=peerID; r.stationIndex=9; r.peerIndex=10; r.unit=unit;
#ifdef ORCHARD_PEER_STANDBY
        if (standby.adapter && !binding.adapter) {
            orchard_peer_standby live{};
            if (!ops.standby(controller,standby,&live)) return false;
            memcpy(r.stationMac,station->bsdMac,6);
            memcpy(r.peerMac,standby.local[1],6);
            if (memcmp(r.stationMac,live.local[0],6) || memcmp(r.peerMac,live.local[1],6)) return false;
        } else
#endif
        {
            memcpy(r.stationMac,binding.local[0],6);
            memcpy(r.peerMac,binding.local[1],6);
        }
        snprintf(r.name,sizeof(r.name),"awdl%u",unit);
        return true;
    }
    bool withdraw();
    void stop(IO80211Controller *c) { assert(c==providerCard && started && !bsd); started=false; }
    void detach(IO80211Controller *c) { assert(c==providerCard && !started && attached); attached=false; }
    bool delayed=false,held=false;
    unsigned requested=0;
    bool getParentEntry(int plane) const { assert(plane==gIOServicePlane); return attached; }
    bool isOpen() const { return held; }
    void finishStop() {
        assert(inactive && !providerCard->work.gate);
        stop(providerCard);
        detach(providerCard);
    }
    bool terminate(unsigned opts) override {
        assert(!opts && !providerCard->work.gate && !inactive && !requested && !bsd);
        inactive=true;
        ++requested;
        if (!delayed) finishStop();
        return true;
    }
    ~OrchardPeerInterface() override { assert(!started && !attached); }
};
struct OrchardPeerPort: IONetworkInterface {
#ifdef ORCHARD_PEER_REPLY
    bool delivering=false;
    struct Delivery {
        OrchardPeerPort *owner;
        explicit Delivery(OrchardPeerPort &p)
            :owner(__atomic_exchange_n(&p.delivering,true,__ATOMIC_ACQ_REL) ? nullptr : &p) {}
        ~Delivery() { if (owner) __atomic_store_n(&owner->delivering,false,__ATOMIC_RELEASE); }
        explicit operator bool() const { return owner!=nullptr; }
    };
#endif
    struct Turn {
        bool *held;
        explicit Turn(OrchardPeerPort &p)
            :held(__atomic_exchange_n(&p.busy,true,__ATOMIC_ACQ_REL) ? nullptr : &p.busy) {}
        ~Turn() { if (held) __atomic_store_n(held,false,__ATOMIC_RELEASE); }
#ifdef ORCHARD_PEER_REPLY
        bool handoffInput(const Delivery &delivery) {
            if (!delivery || &delivery.owner->busy!=held || !delivery.owner->published()) return false;
            __atomic_store_n(held,false,__ATOMIC_RELEASE);
            held=nullptr;
            return true;
        }
#endif
        explicit operator bool() const { return held!=nullptr; }
    };
    OrchardPeerInterface *peer=nullptr;
    bool accepted=false,busy=false;
    unsigned flags=0;
    bool members=false;
    bool groupsCurrent() const { return members; }
    unsigned *getIfnet() { return open ? &flags : nullptr; }
    bool online(unsigned *fn) {
        return fn && fn==getIfnet() && *fn==1 && !inactive && !peer->inactive &&
            peer->ops.paired(peer->ops.host,peer->binding) && published();
    }
    unsigned inputPacket(mbuf_t,unsigned,unsigned);
#ifdef ORCHARD_PEER_INTENT
    unsigned resumed=0;
    void resumeRequested() {
        assert(accepted && published() && !peer->controller->work.gate);
        ++resumed;
    }
#endif
    void allowOutput() {
        assert(!accepted && published() && peer->ops.output);
        accepted=true;
    }
    bool waiting=false,blocked=false,base=false;
#ifdef ORCHARD_PEER_EARLY_MAC
    bool configure(OrchardPeerInterface *p,IO80211SkywalkInterface *,uint64_t start) {
        assert(start && start<=now);
#else
    bool configure(OrchardPeerInterface *p,IO80211SkywalkInterface *) {
#endif
        assert(p->started); peer=p; return fault!=10;
    }
    void registerService() {
        assert(!peer->controller->work.gate && parent && !waiting);
        waiting=true;
        if (fault==15) peer->controller->abortOffer();
    }
    bool published() const { return waiting && peer->bsd; }
#ifdef ORCHARD_PEER_TRY_PUBLISH
    unsigned attemptStep=0;
    bool replaceQueue=false;
#endif
#ifdef ORCHARD_PEER_RELAY
#ifdef ORCHARD_PEER_BIND_GUARD
    bool bindRegistered(uint32_t &step,OrchardPeerBindCheck check) {
        if (!check.current()) return false;
#else
    bool bindRegistered(uint32_t &step) {
#endif
        assert(!peer->controller->work.gate && parent && waiting && !accepted && !published());
#ifdef ORCHARD_PEER_TRY_PUBLISH
        if (attemptStep && step==attemptStep) {
            auto &q=peer->controller->work;
            auto inspect=[](void *ctx) { return static_cast<IO80211WorkQueue *>(ctx)->inGate(); };
            if (!check.enter(check.turn,replaceQueue ? nullptr : &q,inspect,&q)) return false;
        }
#endif
        if (base && open && ++step==3) peer->bsd=true;
        return true;
    }
#endif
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

class MarvellW8897Controller: public IO80211Controller {
public:
    struct Card {
        enum Fault { none, noGetter, wrongSender, duplicate, lostFlag, unexpected, expired,
                     terminate, retainBits, discardWrite } error=none;
        uint8_t bits[19]{8,64,0,0,0,64};
        unsigned loads=0,reads=0;
    } cache;
    struct Plan {
        uint8_t country[2]={'U','S'},channels[166]{};
        Plan() { channels[6]=channels[44]=channels[149]=1; }
    } countryPlan;
    int radioState=1;
    IOReturn getCARD_CAPABILITIES(IO80211SkywalkInterface *,apple80211_capability_data *);
    mbuf_t allocatePacket(unsigned);
    void freePacket(mbuf_t);
    MarvellW8897MlanHost::Context *fMlanContext=nullptr;
    IO80211SkywalkInterface *wifi=nullptr;
    OrchardPeerOwner owner;
    OrchardPeerOwner &peerOwner=owner;
    unsigned reportCalls=0,reported=0;
#ifdef ORCHARD_PEER_START
    unsigned startReport=0;
#ifdef ORCHARD_PEER_RELAY
    unsigned bindReport=0;
#endif
#endif
#ifdef ORCHARD_PEER_SETUP
    unsigned setupCalls=0,setupReport=0;
#endif
    bool setProperty(const char *name,uint32_t bits,unsigned width) {
#ifdef ORCHARD_PEER_RELAY
        if (!strcmp(name,"OrchardPeerBindHistory")) {
            assert(!work.inGate() && !isInactive() && width==32 && bits>bindReport && bits<=3);
            bindReport=bits;
            return true;
        }
#endif
#ifdef ORCHARD_PEER_START
        if (!strcmp(name,"OrchardPeerStartHistory")) {
            assert(!work.inGate() && !isInactive() && width==32 && bits>startReport && bits<=11);
            startReport=bits;
            return true;
        }
#endif
#ifdef ORCHARD_PEER_SETUP
        if (!strcmp(name,"OrchardPeerSetupHistory")) {
            assert(!work.inGate() && !isInactive() && width==32 && !(bits&~0x7fffu));
            assert(bits!=setupReport && (bits&setupReport)==setupReport);
            ++setupCalls;
            setupReport=bits;
            return true;
        }
#endif
        assert(!work.inGate() && !isInactive() && width==32 && !(bits&~511u));
        assert(!strcmp(name,"OrchardPeerCreateHistory") && (bits&reported)==reported);
        assert(!reportCalls || bits!=reported);
        ++reportCalls;
        reported=bits;
        return true;
    }
    bool get(IONetworkInterface *&p) override { return owner.offer(p); }
    void abortOffer() override {
        if (fault==16) {
            const auto before=work.calls;
            assert(owner.advance(this,nullptr,true)==OrchardPeerOwner::Advance::draining);
            assert(before==work.calls);
        } else assert(!owner.stop());
    }
};
inline IOReturn IO80211SkywalkInterface::setVIRTUAL_IF_CREATE(apple80211_virt_if_create_data *p) {
    auto &owner=static_cast<MarvellW8897Controller *>(controller)->peerOwner;
    assert(controller->work.inGate() && role==1 && p);
    auto copy=*p;
    assert(owner.create(this,&copy)!=kIOReturnSuccess);
    if (fault==17) return kIOReturnSuccess;
    auto result=owner.typedCreation(this,*p);
    if (result==kIOReturnSuccess) assert(owner.create(this,p)==kIOReturnNotReady);
    if (fault==18) p->bsd_name[4]='9';
    if (fault==19) return kIOReturnNotReady;
    if (fault==20) ++p->mac[5];
    if (fault==22) ++now;
    if (fault==21) {
        auto *c=static_cast<MarvellW8897Controller *>(controller);
        assert(owner.service(c,c->fMlanContext,21,true)==OrchardPeerOwner::Advance::draining);
    }
    return result;
}
namespace orchard::wifi {
inline void stationCapabilities(uint8_t (&flags)[19]) {
    memset(flags,0,sizeof(flags));
    flags[0]=8;
    flags[1]=flags[5]=64;
}
}
#include "PeerCard.inc"
static bool orchardHasCard(IO80211Controller *owner,uint32_t bit) {
    auto &c=*static_cast<MarvellW8897Controller *>(owner);
    assert(c.work.inGate() && bit<152);
    ++c.cache.reads;
    return c.cache.bits[bit/8]&(1u<<(bit%8));
}
static void orchardLoadCard(IO80211Controller *owner,IO80211SkywalkInterface *sender) {
    auto &c=*static_cast<MarvellW8897Controller *>(owner);
    auto &r=c.cache;
    using Card=MarvellW8897Controller::Card;
    assert(c.work.inGate() && !c.work.onThread() && sender==c.wifi && !sender->isInactive());
#ifdef ORCHARD_PEER_STANDBY
    assert(++r.loads<=3); // idle, confirmed 5 GHz, withdrawal
#else
    assert(++r.loads<=2);
#endif
    if (r.error==Card::noGetter || (r.loads==2 && r.error==Card::retainBits)) return;
    apple80211_capability_data data{};
    assert(c.getCARD_CAPABILITIES(r.error==Card::wrongSender ? nullptr : sender,&data)==kIOReturnSuccess);
    assert(data.version==APPLE80211_VERSION);
#ifndef ORCHARD_PEER_STANDBY
    if (r.loads>1) assert(!(data.capabilities[4]&1));
#endif
    if (r.error==Card::duplicate) assert(!c.owner.advertisedChannel(sender));
    if (r.error==Card::discardWrite) return;
    memcpy(r.bits,data.capabilities,sizeof(r.bits));
    if (r.loads==1) {
        if (r.error==Card::lostFlag) r.bits[5]=0;
        if (r.error==Card::unexpected) r.bits[18]=1;
        if (r.error==Card::expired) now+=100000000;
        if (r.error==Card::terminate) c.owner.endAdmission();
    }
}
#ifdef ORCHARD_CONTROLLER_PEER
static TestService *orchardGetAwdl(IO80211Controller *c) {
    assert(c && c->work.inGate());
    return c->reference.current;
}
static void orchardSetAwdl(IO80211Controller *c,OrchardPeerInterface *p) {
    assert(c && c->work.inGate());
    auto &slot=c->reference;
    if (p) {
        assert(!slot.current && p->getController()==c && !slot.sets++);
        if (!slot.reject) slot.current=p;
    } else {
        assert(slot.sets==1 && slot.current && !slot.clears++);
        if (!slot.hold) slot.current=nullptr;
    }
}
#endif
#include "PeerOwner.inc"
