// SPDX-License-Identifier: GPL-2.0-only
#ifdef KERNEL
#error "Host-only timing gate fixture"
#endif
#include <cassert>
#include <cstdio>
extern "C" {
#include "mlan.h"
#include "PeerMailbox.h"
#ifdef ORCHARD_PEER_STANDBY
#include "PeerDeviceStatus.h"
#endif
}

struct TestMbuf {
    unsigned n=OrchardOutMin;
    uint8_t bytes[OrchardInMax]{};
    bool fail=false;
};
using mbuf_t=TestMbuf *;
namespace MarvellW8897MlanHost {
struct Context {
    orchard_probe &peerProbe,&peerRenew;
    void *adapter;
    t_u32 linkGeneration,associated=1,published=1;
    bool closing=false;
    void *connectLock=nullptr,*mainCall=nullptr;
    void *windowCall=nullptr;
    t_u32 windowState=0;
    t_ptr windowToken=0;
    t_u64 windowOpening=0,windowLatest=0,windowNext=0;
    orchard_local_schedule windowClock{};
    t_u64 windowSample=0;
#ifdef ORCHARD_PEER_STANDBY
    const orchard_secondary *secondary=nullptr;
#endif
#ifdef ORCHARD_PEER_TURNS
    t_u32 peerSignal=0;
#endif
};
#ifdef ORCHARD_PEER_FOLLOW
static Context *following;
static unsigned followCalls;
#endif
static Context *active;
static t_u64 clockNs;
static const t_u64 *workerNow;
static unsigned fault,scheduled;
static bool isShuttingDown(Context *host) { return host->closing; }
#ifdef ORCHARD_PEER_STANDBY
bool readStandby(Context *host,orchard_peer_standby &out) {
    // The C radio harness sets pmoal_handle to its adapter, not the
    // C++ Context used to dispatch the host controller callbacks.
    return host && !isShuttingDown(host) &&
        orchard_read_standby(host->secondary,host->adapter,host->adapter,&out);
}
#endif
static bool locked;
#ifdef ORCHARD_PEER_BURST
static unsigned copyTurns;
static bool takeDuringCopy;
#ifdef ORCHARD_PEER_RX_INFO
static void (*copyInterrupt)();
#endif
#endif
static size_t mbuf_pkthdr_len(mbuf_t b) { return b->n; }
static int mbuf_copydata(mbuf_t b,size_t offset,size_t n,void *dst) {
    assert(!offset && n==b->n && n<=sizeof(b->bytes));
#ifdef ORCHARD_PEER_BURST
#ifdef ORCHARD_PEER_RX_INFO
    if (copyInterrupt) {
        auto run=copyInterrupt;
        copyInterrupt=nullptr;
        __builtin_memcpy(dst,b->bytes,n/2);
        run();
    }
#endif
    if (takeDuringCopy) {
        takeDuringCopy=false;
        auto &p=active->peerRenew;
        if (orchard_out_move(&p.outbox,OrchardOutReady,OrchardOutReading)) {
            assert(!p.outbox.next.count && p.outbox.frame.bytes[17]!=b->bytes[17]);
            assert(orchard_out_current(&p.outbox,OrchardOutReading,&p.publication,&p.result,clockNs));
            orchard_out_drop(&p.outbox,OrchardOutReading);
            ++copyTurns;
        }
    }
#endif
    if (b->fail) return 1;
    __builtin_memcpy(dst,b->bytes,n);
    return 0;
}
static void IOLockLock(void *lock) {
    assert(!locked && lock && lock==active && lock==active->connectLock);
    locked=true;
}
static void IOLockUnlock(void *lock) {
    assert(locked && lock && lock==active && lock==active->connectLock);
    locked=false;
}
using thread_call_param_t=void *;
static uint64_t dueTicks;
static unsigned windowJobs;
static constexpr uint64_t uptime=0x1000;
static void clock_interval_to_deadline(unsigned ns,unsigned scale,uint64_t *out) {
    assert(ns && ns<100000000 && scale==1);
    *out=uptime+ns;
}
static void thread_call_enter_delayed(void *call,uint64_t deadline) {
#ifdef ORCHARD_PEER_FOLLOW
    if (!active && following && following->windowCall==call) {
        assert(workerNow && !locked && deadline>uptime);
        dueTicks=deadline;
        ++windowJobs;
        return;
    }
#endif
    assert(active && call==active->windowCall && call!=active->mainCall && !locked);
    dueTicks=deadline;
    ++windowJobs;
}
static void thread_call_enter(void *call) {
#ifdef ORCHARD_PEER_FOLLOW
    if (!active && following && following->mainCall==call) {
        assert(workerNow && !locked && ++followCalls<21);
        return;
    }
#endif
    if (active && call && call==active->windowCall)
        return thread_call_enter_delayed(call,uptime);
    assert(!locked && active && call==active && call==active->mainCall);
    ++scheduled;
    if (fault==13) active->closing=true;
}
static mlan_status bootTimeCallback(t_void *,t_u64 *now) {
    if (workerNow && !active) {
        *now=*workerNow;
        return MLAN_STATUS_SUCCESS;
    }
    *now=clockNs;
    switch (fault) {
    case 6: ++active->linkGeneration; break;
    case 7: active->associated=0; break;
    case 8: active->published=0; break;
    case 9: active->closing=true; break;
    case 10: active->peerProbe.box.cancelled=1; break;
    case 11: active->peerRenew.box.cancelled=1; break;
    case 12: return MLAN_STATUS_FAILURE;
    }
    return MLAN_STATUS_SUCCESS;
}
#include "PeerWindowWake.inc"
#include "PeerRenew.inc"
#ifdef ORCHARD_PEER_TURNS
#include "PeerSignal.inc"
#include "peer_signal.inc"
#endif
#include "peer_wake.inc"
}

extern "C" void peer_gate(orchard_probe *first,orchard_probe *second,t_u64 sampled) {
    using namespace MarvellW8897MlanHost;
    assert(first && second && first->token && first->token<=UINT32_MAX);
#ifdef ORCHARD_PEER_TURNS
    checkSignals(*first,*second);
#endif
    clockNs=sampled;
    for (unsigned n=0;n<24;++n) {
        Context host{*first,*second,first->reads.owner,t_u32(first->token)};
        auto r=first->result;
        const auto observed=second->observation;
        assert(!first->box.cancelled && !second->box.cancelled);
        assert(stationPeerCurrent(&host,r) && inputPeerCurrent(&host,r));
        switch (n) {
        case 0: ++r.probe; break;
        case 1: ++r.association; break;
        case 2: r.epoch[0]+=2; break;
        case 3: r.epoch[1]+=2; break;
        case 4: r.local[0][5]^=2; break;
        case 5: r.local[1][5]^=2; break;
        case 6: r.bssid[5]^=2; break;
        case 7: ++r.channel; break;
        case 8: ++r.requested_ns; break;
        case 9: --r.sampled_ns; break;
        case 10: ++r.sampled_ns; break;
        case 11: ++r.adapter; break;
        case 12: ++host.linkGeneration; break;
        case 13: host.associated=0; break;
        case 14: host.published=0; break;
        case 15: host.adapter=nullptr; break;
        case 16: host.closing=true; break;
        case 17: first->box.cancelled=1; break;
        case 18: second->box.cancelled=1; break;
        case 19: second->observation=ORCHARD_REJECTED; break;
        case 20: r.probe=uint64_t(UINT32_MAX)+1; break;
        case 21: r=second->result; break;
        case 22: host.adapter=&host; break;
        case 23: r.probe=0; break;
        }
        assert(!stationPeerCurrent(&host,r) && !inputPeerCurrent(&host,r));
        first->box.cancelled=second->box.cancelled=0;
        second->observation=observed;
    }
    std::puts("Station ownership: 24 stale records, connection losses and cancellations refused.");
    for (unsigned i=0;i<10;++i) {
        Context host{*first,*second,first->reads.owner,t_u32(first->token)};
        active=&host;
        scheduled=0;
        host.mainCall=&host;
        TestMbuf packet;
        auto r=first->result;
        __builtin_memcpy(packet.bytes+6,r.local[1],6);
        packet.bytes[12]=0x86;
        packet.bytes[13]=0xdd;
        fault=0;
        switch (i) {
        case 1: packet.n=53; break;
        case 2: packet.n=1499; break;
        case 3: packet.fail=true; break;
        case 4: ++host.linkGeneration; break;
        case 5: ++r.probe; break;
        case 6: packet.bytes[6]^=2; break;
        case 7: packet.bytes[12]=0; break;
        case 8: fault=12; break;
        case 9: fault=6; break;
        }
        assert(outputPeer(&host,r,&packet)==(i==0));
        assert(scheduled==unsigned(!i));
        if (!i) {
            assert(!outputPeer(&host,r,&packet) && scheduled==1);
            assert(orchard_out_move(&second->outbox,OrchardOutReady,OrchardOutReading));
            assert(second->outbox.frame.count==packet.n &&
                   !__builtin_memcmp(second->outbox.frame.bytes,packet.bytes,packet.n));
            orchard_out_drop(&second->outbox,OrchardOutReading);
        }
        assert(second->outbox.state==OrchardOutEmpty);
        active=nullptr;
    }
    scheduled=0;
#ifdef ORCHARD_PEER_BURST
    copyTurns=0;
    for (unsigned i=0;i<64;++i) {
        Context host{*first,*second,first->reads.owner,t_u32(first->token)};
        active=&host;
        host.mainCall=&host;
        TestMbuf b;
        b.n=(i&1) ? OrchardOutMin : OrchardOutMax;
        __builtin_memcpy(b.bytes+6,first->result.local[1],6);
        b.bytes[12]=0x86;
        b.bytes[13]=0xdd;
        fault=0;
        assert(outputPeer(&host,first->result,&b));
        b.bytes[17]=1;
        b.fail=i&2;
        takeDuringCopy=true;
        const bool accepted=outputPeer(&host,first->result,&b);
        assert(!takeDuringCopy && scheduled==i+1);
#ifdef ORCHARD_TX_RECEIPT
        assert(!accepted && second->outbox.state==OrchardOutEmpty);
#else
        assert(accepted!=b.fail && orchard_out_move(&second->outbox,OrchardOutReady,OrchardOutReading));
        orchard_out_drop(&second->outbox,OrchardOutReading);
#endif
        active=nullptr;
    }
    std::printf("Peer copy: %u/64 first packets available during next copy. Host only.\n",copyTurns);
#ifdef ORCHARD_TX_RECEIPT
    assert(copyTurns==64);
#else
    assert(!copyTurns);
#endif
    scheduled=0;
#endif
    for (unsigned n=1;n<=OrchardSyncSequence;n<<=1) {
        const auto key=static_cast<orchard_sync_key>(n);
        for (unsigned i=0;i<=12;++i) {
            Context host{*first,*second,first->reads.owner,t_u32(first->token)};
            active=&host;
            fault=0;
            uint64_t serial=0;
            orchard_sync_request record{};
            orchard_peer_registration r=first->result;
            assert(replyPeer(&host,r,key,serial,&record) && serial);
            assert(record.key==key && record.count==orchard_sync_size(key));
            fault=i;
            switch (i) {
            case 1: ++host.linkGeneration; break;
            case 2: ++r.channel; break;
            case 3: --r.sampled_ns; break;
            case 4: host.adapter=nullptr; break;
            case 5: ++serial; break;
            }
            assert(replyPeer(&host,r,key,serial,nullptr)==(i==0));
            first->box.cancelled=second->box.cancelled=0;
            active=nullptr;
        }
    }
    std::puts("C++ reply gate: 6 confirmed records, 72 stale proofs including 42 clock interruptions.");
}

extern "C" void peer_gate_observation(orchard_probe *second,t_u64 stamp,unsigned interrupt) {
    using namespace MarvellW8897MlanHost;
    auto *first=const_cast<orchard_probe *>(second->original);
    Context host{*first,*second,first->reads.owner,t_u32(first->token)};
    assert(!active && interrupt && interrupt<=17);
    active=&host;
    host.mainCall=active;
    clockNs=stamp;
    scheduled=0;
    fault=interrupt;
    auto r=first->result;
    orchard_observation request{1,2,second->token,{},100000,100};
    auto &link=request.binding;
    link.remote[0]=2; link.remote[1]=8; link.remote[5]=2;
    link.channel=r.channel;
    link.association=r.association;
    __builtin_memcpy(link.local,r.local[1],6);
    __builtin_memcpy(link.epoch,r.epoch,sizeof(link.epoch));
    switch (fault) {
    case 1: ++host.linkGeneration; break;
    case 2: ++r.channel; break;
    case 3: --r.sampled_ns; break;
    case 4: host.adapter=nullptr; break;
    case 5: host.mainCall=nullptr; break;
    }
    assert(queueObservation(&host,r,request,false,nullptr)==(interrupt>13));
    assert(scheduled==unsigned(interrupt>=13));
    if (interrupt==13) assert(second->box.cancelled);
    active=nullptr;
}

extern "C" int peer_gate_clock(orchard_probe *second,unsigned interrupt) {
    using namespace MarvellW8897MlanHost;
    auto *first=const_cast<orchard_probe *>(second->original);
    Context host{*first,*second,first->reads.owner,t_u32(first->token)};
    active=&host;
    host.mainCall=active;
    scheduled=0;
    fault=interrupt;
    auto r=first->result;
    switch (fault) {
    case 1: ++host.linkGeneration; break;
    case 2: ++r.channel; break;
    case 3: --r.sampled_ns; break;
    case 4: host.adapter=nullptr; break;
    case 5: host.mainCall=nullptr; break;
    }
    const bool ok=armPeerClock(&host,r);
    assert(scheduled==unsigned(ok || fault==13));
    if (fault==13) assert(!ok && second->box.cancelled);
    active=nullptr;
    return ok;
}

extern "C" int peer_gate_change(orchard_probe *second,t_u64 clock,const orchard_sync_request *input,
                                uint64_t *ticket,int queue,unsigned interrupt) {
    using namespace MarvellW8897MlanHost;
    auto *first=const_cast<orchard_probe *>(second->original);
    Context host{*first,*second,first->reads.owner,t_u32(first->token)};
    active=&host;
    host.mainCall=active;
    clockNs=clock;
    scheduled=0;
    fault=interrupt;
    auto r=first->result;
    switch (fault) {
    case 1: ++host.linkGeneration; break;
    case 2: ++r.channel; break;
    case 3: --r.sampled_ns; break;
    case 4: host.adapter=nullptr; break;
    case 5: host.mainCall=nullptr; break;
    }
    const auto before=*ticket;
    if (!fault && !queue && input)
        assert(peerProgress(&host,r,before)==OrchardChangeCanConfirm);
    bool ok=changePeer(&host,r,queue,*ticket,input);
    if (!ok) assert(before==*ticket);
    else {
        assert(!fault && scheduled==unsigned(queue) && *ticket);
        assert(peerProgress(&host,r,*ticket+1)==OrchardChangeInvalid);
        assert(peerProgress(&host,r,*ticket)==(queue ? OrchardChangePending : OrchardChangeInvalid));
    }
    first->box.cancelled=second->box.cancelled=0;
    active=nullptr;
    return ok;
}

#include "peer_handoff.inc"
