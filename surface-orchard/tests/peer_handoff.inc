// SPDX-License-Identifier: GPL-2.0-only
// The two C++ work queues share the actual probe, not a second copy of
// its registration. Only the Apple service and port objects are fixtures.
#include "peer_owner_fixture.hpp"
#include "PeerReceipt.inc"
#include "peer_input.inc"

namespace {
namespace Host=MarvellW8897MlanHost;
using Result=OrchardPeerOwner::Result;
struct Handoff {
    OrchardPeerCall call;
    MarvellW8897Controller card;
    IO80211SkywalkInterface station;
    Host::Context host;
    OrchardPeerOwner::Update updates[6];
    unsigned committed=0,read=0;

    Handoff(orchard_probe &first,orchard_probe &second)
        :host{first,second,first.reads.owner,t_u32(first.token)} {
        card.fMlanContext=&host;
        card.wifi=&station;
        station.controller=&card;
        host.connectLock=host.mainCall=&host;
    }
    void enter(t_u64 stamp) {
        assert(!Host::active && !Host::locked);
        Host::active=&host;
        Host::clockNs=now=stamp;
        Host::fault=Host::scheduled=0;
    }
    void leave(unsigned scheduled) {
        assert(Host::active==&host && !Host::locked && Host::scheduled==scheduled);
        Host::active=nullptr;
    }
    static bool current(IO80211Controller *card,const orchard_peer_registration &r) {
        auto *h=static_cast<MarvellW8897Controller *>(card)->fMlanContext;
        return h==Host::active && card->work.gate && Host::samePeerHost(h,r.probe) &&
            orchard_registration_same(&h->peerProbe.result,&r);
    }
    OrchardPeerPort &port() {
        assert(card.client);
        return *static_cast<OrchardPeerPort *>(card.client);
    }
};
static Handoff *path;
}

#include "peer_management.inc"

extern "C" void peer_handoff_begin(orchard_probe *first,orchard_probe *second,t_u64 stamp) {
    assert(!path && !objects && !blocks && first && second);
    path=new Handoff(*first,*second);
    path->enter(stamp);
    auto &c=path->card;
    const auto accepts=[](IO80211Controller *issuer,const void *p,unsigned n) {
        return issuer->work.gate && p && n==sizeof(apple80211_virt_if_create_data);
    };
    using A=OrchardPeerOwner::Advance;
    const OrchardPeerOwner::Start start{first->token,{Handoff::current,&path->call},accepts};
    c.work.gate=false;
    assert(c.owner.advance(&c,&start)==A::waiting && c.owner.advance(&c,nullptr)==A::waiting);
    auto &p=path->port();
    p.open=p.base=p.peer->bsd=true;
    assert(c.owner.advance(&c,nullptr)==A::renewing && c.work.calls==3);
    c.work.gate=true;
    path->leave(1);
}

extern "C" void peer_handoff_create(t_u64 stamp) {
    path->enter(stamp);
    apple80211_virt_if_create_data req{1,{},0,APPLE80211_VIF_AWDL,{}};
    memcpy(req.mac,path->host.peerRenew.result.local[1],sizeof(req.mac));
    auto &owner=path->card.owner;
    assert(owner.create(&path->station,&req)==kIOReturnSuccess && !strcmp(req.bsd_name,"awdl8"));
    assert(owner.create(&path->station,&req)!=kIOReturnSuccess);
    path->leave(0);
}

extern "C" void peer_handoff_observe(t_u64 stamp,const orchard_peer_binding *link) {
    path->enter(stamp);
    auto &owner=path->card.owner;
    auto &renew=path->host.peerRenew;
    orchard_observation request{stationID,peerID,renew.token,*link,100000,100};
    path->card.work.gate=false;
    assert(!owner.observe(request));
    path->card.work.gate=true;
    for (unsigned i=0;i<15;++i) {
        auto bad=request;
        switch (i) {
        case 0: ++bad.station; break;
        case 1: ++bad.peer; break;
        case 2: --bad.probe; break;
        case 3: ++bad.binding.association; break;
        case 4: ++bad.binding.epoch[0]; break;
        case 5: ++bad.binding.epoch[1]; break;
        case 6: bad.binding.local[1]^=2; break;
        case 7: bad.binding.remote[0]|=1; break;
        case 8: memcpy(bad.binding.remote,renew.result.bssid,6); break;
        case 9: ++bad.binding.channel; break;
        case 10: bad.ppm=0; break;
        case 11: bad.ppm=1001; break;
        case 12: bad.worst_ns=0; break;
        case 13: bad.worst_ns=16384000; break;
        case 14: Host::clockNs=renew.result.requested_ns+100000000; break;
        }
        assert(!owner.observe(bad) && renew.prediction.target.phase==OrchardPredictOff);
        Host::clockNs=stamp;
    }
    assert(owner.observe(request) && !owner.observe(request));
    memset(&request,0,sizeof(request));
    path->leave(1);
}

extern "C" void peer_handoff_confirm(t_u64 stamp,unsigned window,
                                      const orchard_rx_latch *left,const orchard_rx_latch *right) {
    path->enter(stamp);
    auto &owner=path->card.owner;
    auto &renew=path->host.peerRenew;
    orchard_confirmation proof{stationID,peerID,renew.token,window,*left,*right};
    for (unsigned i=0;i<9;++i) {
        auto bad=proof;
        switch (i) {
        case 0: ++bad.station; break;
        case 1: ++bad.peer; break;
        case 2: ++bad.probe; break;
        case 3: bad.window=3-window; break;
        case 4: ++bad.left.binding.epoch[1]; break;
        case 5: ++bad.right.binding.association; break;
        case 6: bad.left.binding.remote[4]^=2; bad.right.binding=bad.left.binding; break;
        case 7: bad.window=0; break;
        case 8: Host::clockNs=renew.prediction.last_ns-1; break;
        }
        assert(!owner.confirm(bad) && renew.prediction.target.phase==OrchardPredictReceived);
        Host::clockNs=stamp;
    }
    if (renew.prediction.bracketed) {
        assert(!owner.confirm(proof) && renew.prediction.target.phase==OrchardPredictReceived);
        path->leave(0);
        return;
    }
    assert(owner.confirm(proof) && !owner.confirm(proof));
    memset(&proof,0,sizeof(proof));
    path->leave(1);
}

extern "C" void peer_handoff_offer(t_u64 stamp,const orchard_sync_request *record) {
    path->enter(stamp);
    auto &owner=path->card.owner;
    assert(path->committed<6);
    auto &op=path->updates[path->committed];
    auto input=*record;
    assert(owner.submit(op,input));
    memset(&input,0,sizeof(input));
    assert(owner.complete(op)==Result::waiting);
    orchard_sync_request out{};
    assert(!owner.read(record->key,out));
    path->leave(1);
}

extern "C" void peer_handoff_finish(t_u64 stamp) {
    path->enter(stamp);
    auto &owner=path->card.owner;
    auto &op=path->updates[path->committed++];
    assert(owner.complete(op)==Result::applied);
    assert(owner.complete(op)==Result::invalid && !owner.abandon(op));
    path->leave(0);
}

extern "C" void peer_handoff_read(t_u64 stamp,const orchard_sync_request *expected) {
    path->enter(stamp);
    orchard_sync_request out{};
    assert(path->card.owner.read(expected->key,out));
    assert(out.key==expected->key && out.count==expected->count &&
           !memcmp(out.bytes,expected->bytes,sizeof(out.bytes)));
    ++path->read;
    path->leave(0);
}

extern "C" uint64_t peer_handoff_groups(t_u64 stamp,const orchard_groups *list) {
    path->enter(stamp);
    auto &port=path->port();
    auto &ops=port.peer->ops;
    auto &registration=port.peer->binding;
    assert(port.accepted && port.published() && ops.host==&path->host && ops.groups && list);
    path->card.work.gate=false;
    uint64_t rev=0;
    auto stale=registration;
    ++stale.sampled_ns;
    assert(!ops.groups(ops.host,stale,nullptr,rev) && !rev);
    assert(!ops.groups(ops.host,registration,list,rev));
    assert(ops.groups(ops.host,registration,nullptr,rev) && rev);
    assert(!ops.groups(ops.host,registration,nullptr,rev));
    assert(ops.groups(ops.host,registration,list,rev));
    assert(!ops.groups(ops.host,registration,list,rev));
    path->card.work.gate=true;
    path->leave(1);
    return rev;
}

extern "C" void peer_handoff_output(t_u64 stamp,const t_u8 *ether,unsigned n) {
    path->enter(stamp);
    auto &port=path->port();
    auto &ops=port.peer->ops;
    assert(port.accepted && port.published() && ops.output && ops.host==&path->host);
    TestMbuf packet;
    assert(n<=sizeof(packet.bytes));
    packet.n=n;
    memcpy(packet.bytes,ether,n);
    path->card.work.gate=false;
    assert(ops.output(ops.host,path->host.peerProbe.result,&packet));
    assert(!ops.output(ops.host,path->host.peerProbe.result,&packet));
    path->card.work.gate=true;
    memset(packet.bytes,0xcc,n);
    path->leave(1);
}

extern "C" int peer_handoff_input(t_u64 stamp,unsigned kind,const orchard_peer_registration *first,
                                   const orchard_peer_frame_copy *f,int (*check)(void *),void *arg,
                                   void (*interrupt)()) {
    assert(path && first==&path->host.peerProbe.result && f==&path->host.peerRenew.incoming && check);
    path->enter(stamp);
    auto &port=path->port();
    auto &ctx=path->host;
    auto &card=path->card;
    assert(port.published() && port.accepted && port.open && !port.busy && !inputFrame);
    inputFault=kind;
    inputFrame=f;
    allocatedPackets=freedPackets=submittedPackets=0;
    onCopy=[]() {
        if (inputFault==6) path->port().peer->inactive=true;
        if (inputFault==7) path->host.associated=0;
        if (inputFault==8) path->port().flags=0;
        if (inputFault==9) ++path->host.linkGeneration;
        if (inputFault==17) path->port().members=false;
    };
    if ((kind>=10 && kind<=13) || kind==20) onCopy=interrupt;
    card.work.gate=false;
    port.members=kind>=16 && kind!=18;
    port.flags=kind==4 ? 0 : IFF_UP;
    port.busy=kind==5;
    auto request=*first;
    if (kind==14) ++request.sampled_ns;
    const bool received=card.owner.input(&ctx,request,f->bytes,f->count,check,arg);
    assert(received==(kind==0 || kind==15 || kind==16));
    assert(allocatedPackets==freedPackets+submittedPackets && submittedPackets==(received || kind==3));
    assert(allocatedPackets==(kind!=1 && kind!=4 && kind!=5 && kind!=14 && kind!=18));
    assert(port.busy==(kind==5));
    port.busy=false;
    port.flags=0;
    port.members=false;
    port.peer->inactive=false;
    ctx.associated=1;
    ctx.linkGeneration=t_u32(first->probe);
    card.work.gate=true;
    onCopy=nullptr;
    inputFrame=nullptr;
    path->leave(0);
    return received;
}

extern "C" void peer_handoff_replace(t_u64 stamp,unsigned n) {
    path->enter(stamp);
    auto &p=*path->port().peer;
    p.replaceOnReturn=n&1 ? &stationID : &peerID;
    const auto old=*p.replaceOnReturn;
    auto key=static_cast<orchard_sync_key>(1u<<n);
    orchard_sync_request out{key,17,{0x5a}};
    const auto saved=out;
    assert(!path->card.owner.read(key,out) && !memcmp(&out,&saved,sizeof(out)));
    assert(*p.replaceOnReturn==old+1 && !path->host.peerRenew.publication.state);
    *p.replaceOnReturn=old;
    p.replaceOnReturn=nullptr;
    path->leave(1);
}

extern "C" void peer_handoff_stop(t_u64 stamp,unsigned completed) {
    path->enter(stamp);
    auto &c=path->card;
    for (unsigned key=1;key<=OrchardSyncSequence;key<<=1) {
        orchard_sync_request out{};
        assert(!c.owner.read(static_cast<orchard_sync_key>(key),out) && !out.count);
    }
    assert(path->committed==completed && path->read==completed);
    using A=OrchardPeerOwner::Advance;
    c.work.gate=false;
    assert(c.owner.advance(&c,nullptr,true)==A::draining && c.terminations==1);
    assert(c.owner.advance(&c,nullptr,true)==A::draining && c.terminations==1);
    auto &p=path->port();
    p.inactive=true;
    p.parent=p.open=p.base=false;
    assert(c.owner.advance(&c,nullptr,true)==A::done && c.wifi==&path->station && path->station.bsd);
    path->leave(1);
    delete path;
    path=nullptr;
    assert(!objects && !blocks);
}
