// SPDX-License-Identifier: GPL-2.0-only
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
#include "PeerCall.hpp"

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
#include "peer_protocol_fixture.hpp"
#include "PeerGetters.hpp"
#include "PeerInvoke.hpp"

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
    OrchardPeerCall *call;
    MarvellW8897MlanHost::Context *host=nullptr;
    bool (*reply)(MarvellW8897MlanHost::Context *,const orchard_peer_registration &,orchard_sync_key,
                  uint64_t &,orchard_sync_request *)=nullptr;
    bool (*change)(MarvellW8897MlanHost::Context *,const orchard_peer_registration &,
                   bool,uint64_t &,const orchard_sync_request *)=nullptr;
};
struct OrchardPeerInterface: IO80211SkywalkInterface, OrchardPeerTiming<IO80211AWDLProtocol,OrchardPeerInterface> {
    OrchardPeerCall *calls=nullptr;
    orchard_sync_request wanted{};
    unsigned writes=0,reads=0;
    bool pretend=false,revoke=false;
    uint64_t expected=0;
    bool matchesEnvelope(orchard_sync_key field,const void *p,unsigned n,OrchardPeerCall::Receipt &proof) {
        return calls->match(controller,identity,OrchardPeerCall::Use::confirm,field,p,n,proof);
    }
    bool matchesOutput(orchard_sync_key field,void *p,unsigned n,OrchardPeerCall::Receipt &proof) {
        return calls->match(controller,identity,OrchardPeerCall::Use::reply,field,p,n,proof);
    }
    IOReturn commitSync(const orchard_sync_request &r,const OrchardPeerCall::Receipt &proof) {
        assert(r.key==wanted.key && r.count==wanted.count && proof.ticket()==expected &&
               !memcmp(r.bytes,wanted.bytes,sizeof(r.bytes)));
        ++writes;
        if (revoke) calls->cancel();
        return proof.consume() ? kIOReturnSuccess : kIOReturnNotReady;
    }
    bool readSync(orchard_sync_key key,uint64_t &proof,orchard_sync_request *out) {
        assert(key==wanted.key);
        if (out) {
            assert(!proof);
            proof=47;
            *out=wanted;
        } else {
            assert(proof==47);
            ++reads;
            if (revoke) calls->cancel();
        }
        return true;
    }
    IOReturn invokeTiming(orchard_sync_request &r,bool write) {
        assert(controller->work.gate && !(reinterpret_cast<uintptr_t>(r.bytes)&7));
        if (pretend) return kIOReturnSuccess;
        return orchard_peer_invoke(*this,r.key,r.bytes,write);
    }
    Registration first,second;
    Registration *mExpansionData=fault==5 ? nullptr : &first;
    Registration *mExpansionData2=fault==6 ? nullptr : &second;
    bool attached=false,defer=false,started=false,withdrawn=false;
    unsigned unit=8;
    orchard_peer_registration identity{};
    bool configure(IO80211Controller *c,const orchard_peer_registration &r,OrchardPeerCallbacks callbacks) {
        assert(c->work.gate && !controller && callbacks.host && callbacks.reply && callbacks.change);
        calls=callbacks.call;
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
        r.station=stationID; r.peer=peerID; r.stationIndex=9; r.peerIndex=10; r.unit=unit;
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
    unsigned queued=0,cancelled=0;
    bool wait=false,invalid=false;
    const orchard_sync_request *check=nullptr;
    bool *withdraw=nullptr;
    apple80211_virt_if_create_data *replace=nullptr;
    OrchardPeerCall *duringOffer=nullptr;
};
bool changePeer(Context *ctx,const orchard_peer_registration &r,bool queue,
                uint64_t &ticket,const orchard_sync_request *input) {
    assert(orchard_registration_same(&r,&ctx->first));
    if (!queue) {
        assert(!input);
        ++ctx->cancelled;
        return false;
    }
    assert(input && !ticket);
    if (ctx->check) {
        assert(input!=ctx->check && input->key==ctx->check->key && input->count==ctx->check->count);
        assert(!memcmp(input->bytes,ctx->check->bytes,sizeof(input->bytes)));
    } else if (input->key==OrchardSyncSequence) {
        assert(input->count==400);
        for (unsigned i=0;i<400;++i) assert(input->bytes[i]==(i<204 ? 0x5a : 0));
    } else {
        assert(input->key==OrchardSyncPresence && input->count==8);
        assert(input->bytes[0]==1 && input->bytes[4]==4);
    }
    ticket=++ctx->queued;
    if (ctx->duringOffer) ctx->duringOffer->cancel();
    return true;
}
orchard_change_progress peerProgress(Context *ctx,const orchard_peer_registration &r,uint64_t ticket) {
    assert(orchard_registration_same(&r,&ctx->first));
    if (ctx->invalid) return OrchardChangeInvalid;
    if (ctx->wait && ctx->queued==ticket) return OrchardChangePending;
    return ctx->queued==ticket && !ctx->cancelled ? OrchardChangeCanConfirm : OrchardChangeInvalid;
}
bool readPeer(Context *ctx,uint64_t token,bool fresh,orchard_peer_registration &out) {
    assert(token==21);
    if ((fresh && !ctx->ready) || (!fresh && fault==1)) return false;
    auto &r=fresh ? ctx->second : ctx->first;
    if (now<r.sampled_ns || now-r.requested_ns>=100000000) return false;
    out=r;
    if (fresh && ++ctx->reads==ctx->changeAt) ++out.channel;
    if (fresh && ctx->reads==3) {
        if (ctx->withdraw) *ctx->withdraw=false;
        if (ctx->replace) ctx->replace->role=0;
    }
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
    OrchardPeerCall call;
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
        return owner.prepare(&c,21,{current,&call},allow);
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

static void calls() {
    using Call=OrchardPeerCall;
    using Use=Call::Use;
    Scenario s;
    auto &call=s.call;
    auto &link=s.host.first;
    uint8_t buffer[OrchardSequenceBytes]{};
    unsigned count=0;
    for (unsigned bit=1;bit<=OrchardSyncSequence;bit*=2) {
        auto key=static_cast<orchard_sync_key>(bit);
        unsigned n=orchard_sync_size(key);
        for (Use use:{Use::reply,Use::offer,Use::confirm}) {
            uint64_t ticket=use==Use::confirm ? 81 : 0;
            Call::Receipt old;
            for (unsigned i=0;i<3;++i) {
                assert(!old.current() && !old.consume());
                Call::Scope active(call,&s.c,link,use,key,buffer,n,ticket);
                assert(active);
                Call::Scope nested(call,&s.c,link,use,key,buffer,n,ticket);
                assert(!nested);
                Call::Receipt current,other;
                auto &proof=i ? current : old;
                if (i) assert(!call.match(&s.c,link,use,key,buffer,n,old));
                assert(!call.match(&s.station,link,use,key,buffer,n,proof));
                assert(!call.match(&s.c,link,use,key,buffer+1,n,proof));
                assert(!call.match(&s.c,link,use,key,buffer,n-1,proof));
                assert(!call.match(&s.c,link,use==Use::reply?Use::offer:Use::reply,key,buffer,n,proof));
                assert(!call.match(&s.c,link,use,OrchardSyncComplete,buffer,n,proof));
                for (unsigned j=0;j<6;++j) {
                    auto changed=link;
                    if (j<2) changed.epoch[j]+=2;
                    if (j==2) ++changed.association;
                    if (j==3) ++changed.probe;
                    if (j==4) ++changed.sampled_ns;
                    if (j==5) ++changed.channel;
                    assert(!call.match(&s.c,changed,use,key,buffer,n,proof));
                }
                assert(call.match(&s.c,link,use,key,buffer,n,proof));
                assert(!call.match(&s.c,link,use,key,buffer,n,other));
                assert(call.match(&s.c,link,use,key,buffer,n,proof) && proof.ticket()==ticket);
                if (i==0) continue; // automatic scope exit must revoke old
                if (i==1) call.cancel();
                assert(proof.consume()==(i==2));
                assert(!proof.current() && !proof.consume() && !proof.ticket());
                ++count;
            }
            assert(!Call::Scope(call,&s.c,link,use,key,buffer,n,!ticket));
            assert(!Call::Scope(call,&s.c,link,use,key,buffer,n+1,ticket));
            assert(!Call::Scope(call,&s.c,link,use,key,&call,n,ticket));
            assert(!Call::Scope(call,&s.c,link,use,key,nullptr,n,ticket));
        }
    }
    assert(count==36);
    puts("Peer calls: 18 gate combinations; reuse, reentry, cancellation and one-use completion checked.");
}

static void offer(bool revoke) {
    Scenario s;
    s.verify();
    assert(s.owner.create(&s.station,&s.request)==kIOReturnSuccess);
    uint8_t bytes[400];
    memset(bytes,0x5a,204);
    memset(bytes+204,0xff,196);
    if (revoke) s.host.duringOffer=&s.call;
    uint64_t ticket=0;
    {
        OrchardPeerCall::Scope live(s.call,&s.c,s.host.first,OrchardPeerCall::Use::offer,
                                    OrchardSyncSequence,bytes,sizeof(bytes));
        assert(live);
        assert(s.owner.queueChange(OrchardSyncSequence,bytes,sizeof(bytes),ticket)==!revoke);
    }
    assert(s.host.queued==1 && s.host.cancelled==revoke && ticket==!revoke);
    for (unsigned i=0;i<400;++i) assert(bytes[i]==(i<204 ? 0x5a : 0xff));
    s.close();
}

static void updates() {
    using Update=OrchardPeerOwner::Update;
    using Result=OrchardPeerOwner::Result;
    unsigned tested=0;
    for (unsigned n=1;n<=OrchardSyncSequence;n<<=1) for (unsigned fail=0;fail<9;++fail) {
        const auto key=static_cast<orchard_sync_key>(n);
        Scenario s;
        s.verify();
        auto &o=s.owner;
        auto *target=s.client()->peer;
        auto &value=target->wanted;
        value.key=key;
        value.count=orchard_sync_size(key);
        for (unsigned i=0;i<orchard_sync_active(key);++i) value.bytes[i]=uint8_t(i+7);
        auto input=value;
        memset(input.bytes+orchard_sync_active(key),0xff,sizeof(input.bytes)-orchard_sync_active(key));
        s.host.check=&value;
        orchard_sync_request out{};
        Update op,foreign;
        assert(!o.read(key,out) && !o.submit(op,input));
        assert(o.create(&s.station,&s.request)==kIOReturnSuccess);
        target->pretend=true;
        assert(!o.read(key,out) && !out.count);
        target->pretend=false;
        target->revoke=true;
        assert(!o.read(key,out) && !out.count);
        target->revoke=false;
        assert(o.read(key,out) && out.key==key && out.count==value.count &&
               !memcmp(out.bytes,value.bytes,sizeof(out.bytes)));
        assert(target->reads==2);
        if (fail==1) --input.count;
        if (fail==2) ++input.count;
        if (fail==3) s.host.duringOffer=&s.call;
        const bool good=fail==0 || fail>=4;
        assert(o.submit(op,input)==good);
        assert(!o.submit(op,value));
        assert(o.complete(foreign)==Result::invalid && !o.abandon(foreign));
        if (good) {
            target->expected=1;
            input={};
            out={};
            assert(!o.read(key,out) && !out.count && !o.submit(foreign,value));
            assert(o.progress(1)==OrchardChangeInvalid);
            s.host.wait=true;
            assert(o.complete(op)==Result::waiting && !target->writes);
            s.host.wait=false;
            s.c.work.gate=false;
            assert(o.complete(op)==Result::invalid && !o.abandon(op));
            s.c.work.gate=true;
            if (fail==4) assert(o.abandon(op));
            if (fail==5) s.host.invalid=true;
            if (fail==6) target->pretend=true;
            if (fail==7) target->revoke=true;
            if (fail==8) s.c.prohibited=true;
            assert(o.complete(op)==(fail ? Result::invalid : Result::applied));
            assert(target->writes==unsigned(!fail || fail==7));
            s.c.prohibited=false;
        }
        assert(o.complete(op)==Result::invalid && !o.abandon(op));
        assert(s.host.cancelled==unsigned(fail!=0));
        if (!fail) {
            assert(o.submit(foreign,value));
            target->expected=2;
            assert(o.complete(op)==Result::invalid && !o.abandon(op));
            assert(o.complete(foreign)==Result::applied && target->writes==2);
        }
        ++tested;
        s.close();
    }
    assert(tested==54);
    puts("Peer dispatch: six typed fields, 54 transactions, delayed worker, stale handles, revocations and false success.");
}

static void recycledOwner() {
    using Result=OrchardPeerOwner::Result;
    alignas(Scenario) unsigned char slot[sizeof(Scenario)];
    for (auto changed:{&stationID,&peerID}) {
        OrchardPeerOwner::Update first,second;
        for (bool again:{false,true}) {
            auto &s=*new(slot) Scenario;
            s.verify();
            assert(s.owner.create(&s.station,&s.request)==kIOReturnSuccess);
            auto *target=s.client()->peer;
            target->wanted={OrchardSyncPresence,8,{1,0,0,0,4}};
            target->expected=1;
            assert(s.owner.submit(again ? second : first,target->wanted));
            if (again) {
                assert(s.owner.complete(first)==Result::invalid && !s.owner.abandon(first));
                assert(s.owner.complete(second)==Result::applied && target->writes==1);
            }
            s.close();
            s.~Scenario();
            *changed+=10;
        }
    }
    stationID=1;
    peerID=2;
    puts("Peer dispatch: old requests refused after same-address controller reuse and either port replacement.");
}

int main() {
    recycledOwner();
    updates();
    calls();
    offer(false);
    offer(true);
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
    for (unsigned i=0;i<26;++i) {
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
        case 24: s.host.withdraw=&grant; break;
        case 25: s.host.replace=&s.request; break;
        }
        auto original=s.request;
        assert(s.owner.create(&s.station,&s.request)!=kIOReturnSuccess);
        if (i==25) original.role=0;
        assert(!memcmp(&original,&s.request,sizeof(original)));
        if (i>=24) assert(s.host.reads==3);
        s.station.role=1;
        s.c.wifi=&s.station;
        s.close();
    }
    for (unsigned i=0;i<2;++i) {
        Scenario s;
        s.verify();
        if (i) now+=99999999;
        const uint8_t value[]={1,0,0,0,4,0,0,0};
        uint64_t ticket=0;
        assert(!s.owner.queueChange(OrchardSyncPresence,value,sizeof(value),ticket));
        assert(s.owner.create(s.client()->peer,&s.request)!=kIOReturnSuccess);
        assert(s.owner.create(&s.station,&s.request)==kIOReturnSuccess && !strcmp(s.request.bsd_name,"awdl8"));
        auto again=s.request;
        memset(again.bsd_name,0,sizeof(again.bsd_name));
        assert(s.owner.create(&s.station,&again)==kIOReturnNotReady && !again.bsd_name[0]);
        assert(s.host.reads==3 && !s.host.cancelled);
        {
            OrchardPeerCall::Scope live(s.call,&s.c,s.host.first,OrchardPeerCall::Use::offer,
                                        OrchardSyncPresence,value,sizeof(value));
            assert(live && s.owner.queueChange(OrchardSyncPresence,value,sizeof(value),ticket) && ticket==1);
        }
        assert(s.owner.progress(ticket)==OrchardChangeCanConfirm && s.owner.progress(ticket+1)==OrchardChangeInvalid);
        assert(!s.owner.queueChange(OrchardSyncPresence,value,sizeof(value),ticket));
        assert(s.owner.progress(ticket)==OrchardChangeInvalid);
        ticket=0;
        assert(!s.owner.queueChange(OrchardSyncPresence,value,7,ticket));
        grant=false;
        assert(!s.owner.queueChange(OrchardSyncPresence,value,8,ticket) && !ticket);
        grant=true;
        assert(s.host.queued==1 && s.host.cancelled==3);
        memset(s.request.bsd_name,0,sizeof(s.request.bsd_name));
        s.client()->blocked=true;
        assert(!s.owner.stop() && s.owner.create(&s.station,&s.request)!=kIOReturnSuccess);
        assert(s.host.cancelled==4 && !s.owner.queueChange(OrchardSyncPresence,value,sizeof(value),ticket));
        s.client()->blocked=false;
        s.close();
    }
    assert(!objects && !blocks);
    puts("Peer owner: 2 accepted, 16 interrupted builds, 26 stale and 2 duplicate claims refused. Station retained, no live device.");
}
