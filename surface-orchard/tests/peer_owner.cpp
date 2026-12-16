// SPDX-License-Identifier: GPL-2.0-only
#include "peer_owner_fixture.hpp"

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
bool inputPeerCurrent(Context *,const orchard_peer_registration &) { return false; }
bool groupsPeer(Context *,const orchard_peer_registration &,const orchard_groups *,uint64_t &) {
    return false;
}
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
        Start start{21,{current,&s.call},allow};
        if (n<6) {
            auto &loop=n<2 ? c.work : n<4 ? c.network : c.irq;
            (n&1 ? loop.thread : loop.gate)=true;
        } else if (n==6) c.fMlanWorkLoop=nullptr;
        else if (n==7) c.fMlanWorkLoop=&c.network;
        else if (n==8) c.fMlanWorkLoop=&c.work;
        else if (n==9) start.token=0;
        else if (n==10) start.check=nullptr;
        else if (n==11) start.callbacks.current=nullptr;
        else if (n==12) start.callbacks.call=nullptr;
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
        const Start start{21,{current,&s.call},allow};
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
            assert(c.terminations==1 && o.advance(&c,nullptr,true)==A::draining);
            p->inactive=true;
            p->parent=p->open=p->base=false;
            if (n==17) {
                c.work.interrupt=6;
                assert(o.advance(&c,nullptr,true)==A::draining);
                c.work.interrupt=0;
            }
        }
        assert(o.advance(&c,nullptr,true)==A::done && o.advance(&c,nullptr,true)==A::done);
        assert(c.terminations==(n!=6) && !blocks && o.advance(&c,&start)==A::rejected);
    }
    assert(!objects);
    puts("Peer lifecycle: 36 queue, startup, renewal and asynchronous teardown schedules.");
}

int main() {
    lifecycle();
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
        assert(s.client()->peer->closed && s.client()->peer->bsd);
        assert(!s.owner.stop() && s.host.cancelled==4);
        s.client()->blocked=false;
        s.close();
        assert(s.host.cancelled==4);
    }
    assert(!objects && !blocks);
    puts("Peer owner: 2 accepted, 16 interrupted builds, 26 stale and 2 duplicate claims refused. Station retained, no live device.");
}
