// SPDX-License-Identifier: GPL-2.0-only
#define ORCHARD_PUMP_TEST 1
#include "peer_owner_fixture.hpp"
#include "PeerCapability.hpp"

IOReturn OrchardPeerInterface::commitSync(const orchard_sync_request &r,const OrchardPeerCall::Receipt &proof) {
    assert(r.key==wanted.key && r.count==wanted.count && proof.ticket()==expected &&
           !memcmp(r.bytes,wanted.bytes,sizeof(r.bytes)));
    ++writes;
    if (revoke) calls->cancel();
    return proof.consume() ? kIOReturnSuccess : kIOReturnNotReady;
}
bool OrchardPeerInterface::readSync(orchard_sync_key key,uint64_t &proof,orchard_sync_request *out) {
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

namespace MarvellW8897MlanHost {
bool outputPeer(Context *,const orchard_peer_registration &,mbuf_t) { return false; }
bool groupsPeer(Context *,const orchard_peer_registration &,const orchard_groups *,uint64_t &) {
    return false;
}
bool replyPeer(Context *,const orchard_peer_registration &,orchard_sync_key,
               uint64_t &,orchard_sync_request *) { return false; }
struct Context {
    orchard_peer_registration first{},second{};
#ifdef ORCHARD_PEER_STANDBY
    orchard_peer_standby start{};
#ifdef ORCHARD_PEER_TRY_SESSION
    void *held=nullptr;
    void (*inStandby)(void *)=nullptr;
#endif
#ifdef ORCHARD_PEER_DEMAND
    bool offered=false,joined=false,requested=false;
    bool timingBusy=false;
#endif
#endif
    unsigned reviews=0,disconnectAt=0;
    bool ready=false,accept=true,paired=false;
    unsigned pairChecks=0,losePair=0;
#ifdef ORCHARD_PEER_TURNS
    unsigned accepted=0;
#endif
    uint8_t *lateByte=nullptr;
    unsigned reads=0,changeAt=0;
    unsigned queued=0,cancelled=0;
    bool wait=false,invalid=false;
    const orchard_sync_request *check=nullptr;
    bool *withdraw=nullptr;
    apple80211_virt_if_create_data *replace=nullptr;
    OrchardPeerCall *duringOffer=nullptr;
    void (*wake)(void *)=nullptr;
    void *arg=nullptr;
};
#ifdef ORCHARD_PEER_TURNS
void acceptedPeer(Context *host,const orchard_peer_registration &initial) {
    assert(host && !host->accepted++ && orchard_registration_same(&host->first,&initial));
}
#endif
#ifdef ORCHARD_PEER_IDLE_QUERY
#ifdef ORCHARD_PEER_FOLLOW
#ifdef ORCHARD_PEER_REPEAT
bool repeatPeer(Context *,const orchard_peer_registration &,const orchard_follow_plan *) {
    assert(false && "no pending election in owner-only fixture");
    return false;
}
#endif
bool selectPeer(Context *,const orchard_peer_registration &,const orchard_follow_plan *) {
    assert(false && "no MAC-layer measurement in owner-only fixture");
    return false;
}
#endif
bool peerSyncIdle(Context *host,const orchard_peer_registration &initial) {
    return host->paired && orchard_registration_same(&host->first,&initial) && !host->timingBusy;
}
#endif
bool inputPeerCurrent(Context *host,const orchard_peer_registration &initial) {
    assert(host && orchard_registration_same(&host->first,&initial));
    if (auto wake=host->wake) {
        host->wake=nullptr;
        wake(host->arg);
    }
    if (host->lateByte && host->pairChecks==1) *host->lateByte^=1;
    return host->paired && ++host->pairChecks!=host->losePair;
}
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
#ifdef ORCHARD_PEER_STANDBY
#ifdef ORCHARD_PEER_DEMAND
bool offerPeer(Context *ctx) {
    assert(ctx && !ctx->offered);
    return ctx->offered=true;
}
bool canRequestPeer(Context *ctx,bool joined) {
    return ctx && ctx->offered && !ctx->requested && ctx->joined==joined;
}
bool requestPeer(Context *ctx,bool joined) {
    assert(ctx && ctx->offered && !ctx->requested);
    if (!canRequestPeer(ctx,joined)) return false;
    ctx->requested=true;
    return true;
}
#endif
bool readStandby(Context *ctx,orchard_peer_standby &out) {
    if (!ctx || !orchard_standby_valid(&ctx->start)) return false;
#ifdef ORCHARD_PEER_TRY_SESSION
    if (auto hold=ctx->inStandby) {
        ctx->inStandby=nullptr;
        hold(ctx->held);
    }
#endif
    out=ctx->start;
    return true;
}
#endif
bool stationPeerCurrent(Context *ctx,const orchard_peer_registration &r) {
    if (!ctx) return false;
    ++ctx->reviews;
    if (ctx->disconnectAt && ctx->reviews>=ctx->disconnectAt) return false;
    return fault!=11 && r.sampled_ns==ctx->first.sampled_ns &&
           orchard_registration_same(&r,&ctx->first);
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

static bool grant=true;
static bool allow(IO80211Controller *,const void *data,unsigned size) {
    return grant && data && size==32;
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
#ifdef ORCHARD_PEER_STANDBY
        host.start={host.first.adapter,{host.first.epoch[0],host.first.epoch[1]},{}};
        memcpy(host.start.local,host.first.local,sizeof(host.start.local));
        station.stationAddress(host.start.local[0],true);
#endif
    }
    bool begin() {
        IONetworkInterface *out=nullptr;
        assert(!c.get(out) && !out && !owner.publish());
        return owner.prepare(&c,21,&call,allow);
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
#ifdef ORCHARD_PEER_START
        assert(owner.startHistory()==11);
#endif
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
    for (unsigned n=1;n<=OrchardSyncSequence;n<<=1) for (unsigned fail=0;fail<11;++fail) {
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
            if (fail==9) target->replaceOnReturn=&stationID;
            if (fail==10) target->replaceOnReturn=&peerID;
            assert(o.complete(op)==(fail ? Result::invalid : Result::applied));
            assert(target->writes==unsigned(!fail || fail==7 || fail>=9));
            if (target->replaceOnReturn) --*target->replaceOnReturn;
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
    assert(tested==66);
    puts("Peer dispatch: six typed fields, 66 transactions, delayed worker, stale handles, revocations and replaced ports.");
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

static void lifecycle() {
    using A=OrchardPeerOwner::Advance;
    using Start=OrchardPeerOwner::Start;
    for (unsigned n=0;n<17;++n) {
        Scenario s;
        auto &c=s.c;
        auto &o=s.owner;
        c.work.gate=false;
        Start start{21,&s.call,allow};
        if (n<6) {
            auto &loop=n<2 ? c.work : n<4 ? c.network : c.irq;
            (n&1 ? loop.thread : loop.gate)=true;
        } else if (n==6) c.fMlanWorkLoop=nullptr;
        else if (n==7) c.fMlanWorkLoop=&c.network;
        else if (n==8) c.fMlanWorkLoop=&c.work;
        else if (n==9) start.token=0;
        else if (n==10) start.check=nullptr;
        else if (n==11) start.token=uint64_t(UINT32_MAX)+1;
        else if (n==12) start.call=nullptr;
        else if (n==13) executing=nullptr;
        OrchardPeerOwner wrong;
        assert((n==14 ? wrong : o).advance(n==15 ? nullptr : &c,&start,n==16)==A::rejected);
        executing=&worker;
        assert(!c.work.calls && !c.client && !s.host.second.probe);
    }
    for (unsigned n=0;n<19;++n) {
        Scenario s;
        auto &c=s.c;
        auto &o=s.owner;
        c.work.gate=false;
        const Start start{21,&s.call,allow};
        if (n<=6) c.work.interrupt=n;
        if (n==7) fault=14;
        if (n==8) fault=15;
        if (n==18) fault=16;
        const auto begun=o.advance(&c,&start);
        c.work.interrupt=0;
        fault=0;
        if (n>=1 && n<=4) {
            assert(begun==A::rejected && !c.client && o.advance(&c,nullptr,true)==A::done);
            assert(o.advance(&c,&start)==A::rejected);
            continue;
        }
        if ((n>=6 && n<=8) || n==18) {
            assert(begun==A::draining && o.advance(&c,&start)==A::rejected);
        } else {
            assert(begun==A::waiting && o.advance(&c,&start)==A::rejected);
            assert(o.advance(&c,nullptr)==A::waiting && !s.host.second.probe);
            auto *p=s.client();
            p->open=p->base=p->peer->bsd=true;
            now+=500000000;
            if (n==9) c.prohibited=true;
            if (n==10) p->inactive=true;
            if (n==11) s.host.accept=false;
            if (n==12) c.work.interrupt=6;
            if (n==13) c.inactive=true;
            const auto result=o.advance(&c,nullptr);
            c.work.interrupt=0;
            if (n==9 || n==10 || n==13) assert(result==A::rejected && !s.host.second.probe);
            else if (n==11 || n==12) assert(result==A::draining && !!s.host.second.probe==(n==11));
            else assert(result==A::renewing && s.host.second.probe==24);
            assert(o.advance(&c,nullptr)==A::rejected);
        }
        if (n==14) s.client()->blocked=true;
        if (n==15) c.work.interrupt=6;
        if (n==16) c.work.interrupt=1;
        assert(o.advance(&c,nullptr,true)==A::draining);
        if (n>=14 && n<=16) {
            assert(!c.terminations);
            c.work.interrupt=0;
            s.client()->blocked=false;
            assert(o.advance(&c,nullptr,true)==A::draining);
        }
        if (c.client) {
            auto *p=s.client();
            assert(c.terminations==unsigned(n!=10) && o.advance(&c,nullptr,true)==A::draining);
            p->inactive=true;
            p->parent=p->open=p->base=false;
            if (n==17) {
                c.work.interrupt=6;
                assert(o.advance(&c,nullptr,true)==A::draining);
                c.work.interrupt=0;
            }
        }
        assert(o.advance(&c,nullptr,true)==A::done && o.advance(&c,nullptr,true)==A::done);
        assert(c.terminations==(n!=6 && n!=10) && !blocks && o.advance(&c,&start)==A::rejected);
    }
    assert(!objects);
    puts("Peer lifecycle: 36 queue, startup, renewal and asynchronous teardown schedules.");
}

static void controllerOwnership() {
    for (unsigned n=1;n<=6;++n) {
        Scenario s;
        if (n<=4) assert(s.begin());
        else s.build();
        s.c.work.gate=false;
        s.host.disconnectAt=s.host.reviews+(n<=4 ? n : n-4);
        if (n<=4) {
            assert(!s.owner.publish());
            assert(bool(s.c.client)==(n>=3));
            if (s.c.client) assert(s.client()->waiting==(n==4));
        } else {
            assert(!s.owner.refresh() && !!s.host.second.probe==(n==6));
        }
        assert(s.host.reviews==s.host.disconnectAt);
        s.close();
    }
    for (unsigned n=0;n<13;++n) {
        Scenario s;
        s.verify();
        auto &card=s.c;
        auto *peer=s.client()->peer;
        auto r=s.host.first;
        const auto validate=peer->ops.current;
        assert(validate && validate(&card,r));
        MarvellW8897Controller other;
        assert(!validate(nullptr,r) && !validate(&other,r));
        const auto first=r;
        switch (n) {
        case 0: r.sampled_ns++; break;
        case 1: r.epoch[1]+=2; break;
        case 2: r.local[1][5]^=2; break;
        case 3: ++r.association; break;
        case 4: ++s.host.first.association; break;
        case 5: ++s.host.first.sampled_ns; break;
        case 6: ++s.host.first.probe; break;
        case 7: s.host.first.bssid[5]^=2; break;
        case 8: card.work.gate=false; break;
        case 9: card.prohibited=true; break;
        case 10: card.fMlanContext=nullptr; break;
        case 11: card.wifi=nullptr; break;
        case 12: card.inactive=true; break;
        }
        assert(!validate(&card,r));
        if (n>=4) {
            assert(s.owner.create(&s.station,&s.request)!=kIOReturnSuccess);
            assert(!s.request.bsd_name[0]);
        }
        s.host.first=first;
        card.work.gate=true;
        card.prohibited=card.inactive=false;
        card.fMlanContext=&s.host;
        card.wifi=&s.station;
        s.close();
        assert(!validate(&card,first));
    }
    puts("Controller-owned station check: 6 interruptions, 13 stale leases and post-retirement calls refused.");
}

static void capabilities() {
    const uint8_t country[]={'U','S'};
    uint8_t channels[166]{};
    channels[6]=channels[44]=channels[149]=1;
    channels[36]=1;
#ifdef ORCHARD_HOME_36
    const unsigned homes[]={6,36,44,149};
    const bool allow36=true;
#else
    const unsigned homes[]={6,44,149};
    const bool allow36=false;
#endif
    auto check=[&](unsigned home,const uint8_t (&cc)[2],bool peer) {
        uint8_t bits[19],expected[19];
        memset(bits,0x88,sizeof(bits));
        memcpy(expected,bits,sizeof(bits));
        if (peer) expected[4]|=1;
        if (peer && home!=6) expected[3]|=0x20;
        orchard::wifi::addPeerCapability(home,cc,channels,bits);
        orchard::wifi::addPeerCapability(home,cc,channels,bits);
        assert(!memcmp(expected,bits,sizeof(bits)));
    };
    for (unsigned n=0;n<256;++n) {
        check(n,country,n==6 || n==44 || n==149 || (n==36 && allow36));
        for (unsigned home : homes) {
            channels[home]=uint8_t(n);
            check(home,country,n==1);
            channels[home]=1;
            channels[6]=uint8_t(n);
            check(home,country,n==1);
            channels[6]=1;
        }
        const uint8_t a[]={'U',uint8_t(n)},b[]={uint8_t(n),'S'};
        check(6,a,n>='A' && n<='Z');
        check(44,b,n>='A' && n<='Z');
        check(36,a,allow36 && n>='A' && n<='Z');
        check(36,b,allow36 && n>='A' && n<='Z');
    }
    check(UINT32_MAX,country,false);
    for (unsigned home : {6u,11u,36u,44u,149u}) {
        Scenario s;
        s.host.first.channel=home;
        s.c.countryPlan.channels[36]=1;
        auto read=[&]() { return s.owner.peerChannel(&s.station); };
        assert(!read());
        if (home==11 || (home==36 && !allow36)) {
            assert(!s.begin() && !s.c.client && !read());
            continue;
        }
        s.verify();
        assert(!read());
        s.host.paired=true;
        assert(read()==home && !s.owner.peerChannel(s.client()->peer));
        s.host.losePair=s.host.pairChecks+2;
        assert(!read());
        s.host.changeAt=s.host.reads+1;
        assert(!read());
        s.c.work.gate=false;
        assert(!read());
        s.c.work.gate=true;
        const auto sample=now;
        now+=100000000;
        assert(!read());
        now=sample;
        assert(s.owner.create(&s.station,&s.request)==kIOReturnSuccess);
        now+=500000000;
        assert(read()==home);
        s.c.prohibited=true;
        assert(!read());
        s.c.prohibited=false;
        s.host.paired=false;
        assert(!read());
        s.host.paired=true;
        s.host.disconnectAt=s.host.reviews+1;
        assert(!read());
        s.close();
        assert(!read());
    }
    printf("Peer capabilities: %u channel, country and plan cases, expiry, lost pair and withdrawal.\n",
           allow36 ? 3329u : 2817u);
}

static void service() {
    using A=OrchardPeerOwner::Advance;
    using Creation=OrchardPeerOwner::Creation;
    for (unsigned n=0;n<38;++n) {
        Scenario s;
        auto &c=s.c;
        auto &o=s.owner;
        auto step=[&](bool close=false) { return o.service(&c,&s.host,21,close); };
        auto refs=[&](unsigned count) {
            assert(c.work.refs==count && c.irq.refs==count && c.network.refs==count);
            assert(c.refs>=count && s.station.refs>=count);
        };
        assert(step()==A::rejected);
        c.work.gate=false;
        assert(o.service(&c,nullptr,21)==A::rejected);
        assert(o.service(&c,&s.host,0)==A::rejected);
        assert(o.service(&c,&s.host,uint64_t(UINT32_MAX)+1)==A::rejected);
        refs(1);
        if (n==0) {
            assert(step(true)==A::done && step()==A::rejected);
            continue;
        }
        if (n<=4) c.work.interrupt=n;
        if (n==5) fault=1;
        if (n==6) fault=16;
        auto result=step();
        c.work.interrupt=fault=0;
        refs(2);
        if (n<=6) assert(result==A::draining);
        else {
            assert(result==A::waiting && step()==A::waiting);
            assert(o.service(&c,&s.host,22)==A::rejected);
            auto otherLoop=c.fMlanWorkLoop;
            c.fMlanWorkLoop=&c.network;
            assert(step()==A::rejected);
            c.fMlanWorkLoop=otherLoop;
            auto *p=s.client();
            p->open=p->base=p->peer->bsd=true;
            now+=500000000;
            if (n==7) c.prohibited=true;
            if (n==8) s.host.accept=false;
            if (n==9) s.station.inactive=true;
            result=step();
            if (n<=9) assert(result==A::draining);
            else {
                assert(result==A::renewing && step()==A::renewing);
                auto r=s.host.second;
                switch (n) {
                case 10: ++r.epoch[0]; break;
                case 11: ++r.epoch[1]; break;
                case 12: ++r.association; break;
                case 13: ++r.adapter; break;
                case 14: ++r.requested_ns; break;
                case 15: ++r.sampled_ns; break;
                case 16: --r.sampled_ns; break;
                case 17: ++r.channel; break;
                case 18: ++r.probe; break;
                case 19: ++r.local[0][5]; break;
                case 20: ++r.local[1][5]; break;
                case 21: ++r.bssid[5]; break;
                case 22: s.request.role=1; break;
                case 23: s.request.bsd_name[0]='x'; break;
                case 24: ++s.request.mac[5]; break;
                case 25: s.host.changeAt=2; break;
                case 26: now+=100000000; break;
                case 27: s.host.disconnectAt=s.host.reviews+1; break;
                }
                Creation job(r,s.request);
                assert(!job.name() && o.submit(&s.station,job)!=kIOReturnSuccess);
                c.work.gate=true;
                s.host.ready=n!=28;
                s.host.paired=n!=35;
                if (n==36 || n==37) s.host.losePair=n-35;
                assert(o.create(&s.station,&s.request)!=kIOReturnSuccess);
                assert(o.submit(p->peer,job)!=kIOReturnSuccess);
                if (n>=30 && n<35) fault=n-13;
                const auto ok=o.submit(&s.station,job)==kIOReturnSuccess;
                fault=0;
                assert(ok==(n==29) && bool(job.name())==ok);
                if ((n>=30 && n<=35) || n==37) assert(!o.peerChannel(&s.station));
                assert(p->accepted==ok);
                if (ok) assert(!strcmp(job.name(),"awdl8") && !s.request.bsd_name[0]);
                s.host.ready=true;
                s.host.disconnectAt=s.host.changeAt=0;
                assert(o.submit(&s.station,job)!=kIOReturnSuccess);
                c.work.gate=false;
            }
        }
        if (result!=A::draining || n==5 || n==6 || n==8) {
            result=step(true);
            assert(result==A::draining || result==A::done);
        }
        if (c.client) {
            auto *p=s.client();
            assert(step(true)==A::draining && c.terminations==1);
            refs(2);
            p->inactive=true;
            p->parent=p->open=p->base=false;
        }
        assert(step(true)==A::done && step(true)==A::done && step()==A::rejected);
        refs(1);
    }
    assert(!objects);
    puts("Peer session: 38 gated dispatch, shutdown and pinned-lifetime schedules.");
}

static void typedCreation() {
    using A=OrchardPeerOwner::Advance;
    constexpr unsigned refusal=23;
    for (unsigned i=0;i<refusal+sizeof(apple80211_virt_if_create_data);++i) {
        Scenario s;
        auto &c=s.c;
        auto &o=s.owner;
        auto turn=[&](bool close=false) { return o.service(&c,&s.host,21,close); };
        auto &v=s.request;
        assert(!o.creationHistory());
        assert(o.typedCreation(&s.station,v)==kIOReturnNotReady);
        assert(o.creationHistory()==(2|4));
        c.work.gate=false;
        assert(turn()==A::waiting);
        auto *p=s.client();
        p->open=p->base=p->peer->bsd=true;
        now+=500000000;
        assert(turn()==A::renewing);
        s.host.ready=s.host.paired=true;
        assert(o.typedCreation(&s.station,v)==kIOReturnNotReady);
        c.work.gate=true;
        assert(o.typedCreation(p->peer,v)==kIOReturnNotReady);
        switch (i) {
        case 0: break;
        case 1: v.role=1; break;
        case 2: v.unk1=1; break;
        case 3: ++v.version; break;
        case 4: v.bsd_name[15]='x'; break;
        case 5: ++v.mac[1]; break;
        case 6: s.host.ready=false; break;
        case 7: s.host.losePair=1; break;
        case 8: s.host.losePair=2; break;
        case 9: s.host.disconnectAt=s.host.reviews+2; break;
        case 10: s.host.changeAt=2; break;
        case 11: s.host.replace=&v; break;
        case 12: now+=100000000; break;
        case 13: p->peer->unit=9; break;
        case 14: s.host.paired=false; break;
        case 15: c.prohibited=true; break;
        case 16: c.radioState=0; break;
        case 17: c.radioState=-1; break;
        case 18: c.countryPlan.country[0]=0; break;
        case 19: c.countryPlan.channels[6]=0; break;
        case 20: c.countryPlan.channels[6]=2; break;
        case 21: s.host.lateByte=&c.countryPlan.channels[6]; break;
        case 22: s.host.lateByte=&c.countryPlan.country[0]; break;
        default: s.host.lateByte=reinterpret_cast<uint8_t *>(&v)+(i-refusal);
        }
        const auto before=v;
        const auto result=s.station.setVIRTUAL_IF_CREATE(&v);
        assert((result==kIOReturnSuccess)==(i==0) && p->accepted==(i==0));
        const auto bits=o.creationHistory();
        assert((bits&6)==6 && !(bits&~511u) && bool(bits&256)==(i==0));
        assert(bool(bits&8)==(i==1) && bool(bits&64)==(i==5));
        if (i==5) assert(bits&128);
        if (i==6) assert(bits&16);
        if (i==12) assert(bits&32);
        auto expected=before;
        if (i==0) memcpy(expected.bsd_name,"awdl8",6);
        if (i==11) expected.role=0;
        if (i>=refusal) {
            assert(s.host.pairChecks==2);
            reinterpret_cast<uint8_t *>(&expected)[i-refusal]^=1;
        }
        assert(!memcmp(&expected,&v,sizeof(v)));
#ifdef ORCHARD_PEER_STATION
        if (i==0) {
            auto retry=before;
            now+=500000000; // Original proof expired. Only the live ports can answer.
            assert(o.typedCreation(&s.station,retry)==kIOReturnSuccess && !memcmp(&retry,&v,sizeof(v)));
            assert(o.typedCreation(&s.station,retry)==kIOReturnSuccess && !memcmp(&retry,&v,sizeof(v)));
            for (unsigned j=0;j<sizeof(retry);j++) {
                auto wrong=before;
                reinterpret_cast<uint8_t *>(&wrong)[j]^=1;
                const auto keep=wrong;
                assert(o.typedCreation(&s.station,wrong)!=kIOReturnSuccess && !memcmp(&wrong,&keep,sizeof(wrong)));
                auto changing=before;
                s.host.pairChecks=0;
                s.host.lateByte=reinterpret_cast<uint8_t *>(&changing)+j;
                assert(o.typedCreation(&s.station,changing)!=kIOReturnSuccess &&
                       !memcmp(&changing,&keep,sizeof(changing)));
                s.host.lateByte=nullptr;
            }
            retry=before;
            s.host.paired=false;
            assert(o.typedCreation(&s.station,retry)!=kIOReturnSuccess && !memcmp(&retry,&before,sizeof(retry)));
            s.host.paired=true;
            ++p->peer->unit;
            assert(o.typedCreation(&s.station,retry)!=kIOReturnSuccess && !memcmp(&retry,&before,sizeof(retry)));
            --p->peer->unit;
            assert(p->accepted && o.typedCreation(&s.station,retry)==kIOReturnSuccess);
        } else if (i>=refusal) {
#else
        if (i==0 || i>=refusal) {
#endif
            auto retry=before;
            assert(o.typedCreation(&s.station,retry)!=kIOReturnSuccess && !retry.bsd_name[0]);
        }
        c.work.gate=false;
        assert(turn(true)==A::draining && c.terminations==1);
        p->inactive=true;
        p->parent=p->open=p->base=false;
        assert(turn(true)==A::done && c.refs==1 && s.station.refs==1);
    }
    assert(!objects);
    puts("Typed CREATE: assigned name only, 22 refusals and all 32 late byte changes.");
#ifdef ORCHARD_PEER_STATION
    puts("Typed CREATE lookup: one live name, 64 request mutations, lost pair and port changes refused.");
#endif
}

#ifdef ORCHARD_CONTROLLER_PEER
static void controllerPeer() {
    using A=OrchardPeerOwner::Advance;
    enum Mode { own, prior, foreign, refused, replaced, lost, delayed, republished, unclaimed };
    for (Mode mode:{own,prior,foreign,refused,replaced,lost,delayed,republished,unclaimed}) {
        Scenario s;
        auto &c=s.c;
        auto &r=c.reference;
        auto turn=[&](bool close=false) { return s.owner.service(&c,&s.host,21,close); };
        c.work.gate=false;
        assert(turn()==A::waiting);
        auto p=s.client();
        p->open=p->base=p->peer->bsd=true;
        now+=500000000;
        assert(turn()==A::renewing);
        assert(!r.sets && !r.clears && !r.current);
        if (mode==unclaimed) {
            r.current=p->peer;
            assert(turn(true)==A::draining && c.terminations==1);
            p->inactive=true;
            p->parent=p->open=p->base=false;
            assert(turn(true)==A::draining && r.current==p->peer);
            r.current=nullptr;
            assert(turn(true)==A::done && !r.sets && !r.clears);
            continue;
        }
        s.host.ready=s.host.paired=true;
        c.work.gate=true;
        if (mode==prior) r.current=p->peer;
        if (mode==foreign) r.current=&s.station;
        r.reject=mode==refused;
        const bool success=mode!=foreign && mode!=refused;
        auto first=s.request;
        assert((s.station.setVIRTUAL_IF_CREATE(&first)==kIOReturnSuccess)==success);
        assert(p->accepted==success && bool(first.bsd_name[0])==success);
        assert(r.sets==unsigned(mode!=foreign && mode!=prior) && !r.clears);
        if (success) assert(r.current==p->peer);
        if (mode==replaced) r.current=&s.station;
        if (mode==lost) r.current=nullptr;
        if (success) assert(p->peer->templateAllowed()==(mode!=replaced && mode!=lost));
        auto again=s.request;
        assert((s.owner.typedCreation(&s.station,again)==kIOReturnSuccess)==
               (success && mode!=replaced && mode!=lost));
        c.work.gate=false;
        if (mode==replaced || mode==lost) {
            assert(s.owner.refreshCapabilities(&c,&s.host,21)==OrchardPeerOwner::Refresh::refused);
            assert(!c.cache.reads && !r.clears && r.sets==1);
        }
        if (mode==delayed) {
            r.hold=true;
            for (unsigned i=0;i<3;++i) {
                assert(turn(true)==A::draining && !c.terminations);
                assert(r.current==p->peer && r.clears==1);
            }
            r.current=nullptr;
        }
        assert(turn(true)==A::draining && c.terminations==1);
        p->inactive=true;
        p->parent=p->open=p->base=false;
        if (mode==republished) r.current=p->peer;
        if (mode==prior || mode==republished) {
            assert(r.current==p->peer && turn(true)==A::draining);
            r.current=nullptr;
        }
        assert(turn(true)==A::done);
        assert(r.current==((mode==foreign || mode==replaced) ? &s.station : nullptr));
        assert(r.clears==unsigned(mode==own || mode==delayed || mode==republished));
    }
    assert(!objects);
    puts("Controller peer: 9 lifetimes, no foreign replacement, no repeated assignment or clear.");
}
#endif

static void linkLoss() {
    using A=OrchardPeerOwner::Advance;
    for (unsigned trial=0;trial<10;++trial) {
        Scenario s;
        auto &c=s.c;
        auto &o=s.owner;
        auto turn=[&](bool close=false) { return o.service(&c,&s.host,21,close); };
        c.work.gate=false;
        assert(turn()==A::waiting);
        auto *p=s.client();
        p->open=p->base=p->peer->bsd=true;
        now+=500000000;
        assert(turn()==A::renewing);
        const bool accepted=trial>=5;
        if (accepted) {
            s.host.ready=s.host.paired=true;
            c.work.gate=true;
            OrchardPeerOwner::Creation op(s.host.second,s.request);
            assert(o.submit(&s.station,op)==kIOReturnSuccess && op.name());
            c.work.gate=false;
            now+=2000000000;
            assert(turn()==A::renewing);
        }
        switch (trial%5) {
        case 0: s.host.disconnectAt=s.host.reviews+1; break;
        case 1: p->peer->bsd=false; break;
        case 2: p->inactive=true; break;
        case 3: p->peer->inactive=true; break;
        case 4:
            if (accepted) s.host.paired=false;
            else {
                now+=99999999;
                assert(turn()==A::renewing);
                ++now;
            }
            break;
        }
        assert(turn()==A::draining);
        assert(turn()==A::draining && c.terminations==unsigned(trial%5!=2));
        if (trial%5==3) p->peer->finishStop();
        p->inactive=true;
        p->parent=p->open=p->base=false;
        assert(turn(true)==A::done && c.refs==1 && c.work.refs==1 && c.irq.refs==1);
        assert(s.station.refs==1 && !blocks && c.network.refs==1);
    }
    assert(!objects);
    puts("Peer session: 10 association, publication, pairing and renewal failures drained.");
}

static void registrationTimes() {
    using A=OrchardPeerOwner::Advance;
    for (unsigned mode=0;mode<8;++mode) {
        Scenario s;
        auto &c=s.c;
        auto &o=s.owner;
        auto turn=[&](bool close=false) { return o.service(&c,&s.host,21,close); };
        c.work.gate=false;
        assert(turn()==A::waiting);
        auto *p=s.client();
        now+=4999999999ULL;
        assert(turn()==A::waiting);
        if (mode!=4 && mode!=7) p->open=p->base=p->peer->bsd=true;
        if (mode<4) {
            assert(turn()==A::renewing);
            // The renewal command is dispatched later than the BSD witness.
            // Its own clock must not silently extend the registration.
            auto &r=s.host.second;
            r.requested_ns+=40000000;
            r.sampled_ns=r.requested_ns+1;
            s.host.ready=s.host.paired=true;
            now+=mode<2 ? 100000000 : 99999999;
            c.work.gate=true;
            if (!mode) assert(!o.peerChannel(&s.station));
            else {
                OrchardPeerOwner::Creation job(r,s.request);
                if (mode==2) fault=22;
                const bool ok=o.submit(&s.station,job)==kIOReturnSuccess;
                fault=0;
                assert(ok==(mode==3) && bool(job.name())==ok && p->accepted==ok);
                assert(!o.creationHistory()); // Not an external family request.
            }
            c.work.gate=false;
            assert(turn(true)==A::draining);
        } else {
            if (mode<6) ++now;
            else now=s.host.first.sampled_ns-1;
            assert(turn()==A::draining && !s.host.second.probe);
        }
        assert(turn(true)==A::draining && c.terminations==1);
        p->inactive=true;
        p->open=p->base=p->parent=false;
        assert(turn(true)==A::done && c.refs==1 && c.work.refs==1 && c.irq.refs==1);
        assert(s.station.refs==1 && !blocks && c.network.refs==1);
    }
    assert(!objects);
    puts("Peer session: 8 publication and dispatch clock boundaries.");
}

#include "peer_pump.inc"
#include "peer_template.inc"
#include "peer_indication.inc"

int main() {
    templateRecords();
    templateOwnership();
    indicationRecords();
    indicationOwnership();
    pump();
    typedCreation();
#ifdef ORCHARD_CONTROLLER_PEER
    controllerPeer();
#endif
    registrationTimes();
    service();
    linkLoss();
    capabilities();
    controllerOwnership();
    lifecycle();
    recycledOwner();
    updates();
    calls();
    offer(false);
    offer(true);
#ifdef ORCHARD_PEER_START
    for (fault=23;fault<=25;++fault) {
        MarvellW8897Controller other;
        OrchardPeerInterface::otherCard=&other;
        Scenario s;
        assert(!s.begin() && !s.c.client && !s.owner.publish());
        assert(s.owner.startHistory()==6);
        s.close();
        assert(s.owner.startHistory()==6);
        OrchardPeerInterface::otherCard=nullptr;
    }
    puts("Peer start: delayed identity, absent/wrong owner and post-start role change checked.");
#endif
    for (fault=1;fault<=11;++fault) {
        Scenario s;
        assert(!s.begin());
        assert(!s.owner.witness() && !s.owner.publish());
        if (fault==10) s.close();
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
        assert(s.client()->peer->closed && s.client()->peer->bsd);
        assert(!s.owner.stop() && s.host.cancelled==4);
        s.client()->blocked=false;
        s.close();
        assert(s.host.cancelled==4);
    }
    assert(!objects && !blocks);
    puts("Peer owner: 2 accepted, 16 interrupted builds, 26 stale and 2 duplicate claims refused. Station retained, no live device.");
}
