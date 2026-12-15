// SPDX-License-Identifier: GPL-2.0-only
#ifdef KERNEL
#error "Host-only timing gate fixture"
#endif
#include <cassert>
#include <cstdio>
extern "C" {
#include "mlan.h"
#include "PeerMailbox.h"
}

namespace MarvellW8897MlanHost {
struct Context {
    orchard_probe &peerProbe,&peerRenew;
    void *adapter;
    t_u32 linkGeneration,associated=1,published=1;
    bool closing=false;
    void *connectLock=nullptr,*mainCall=nullptr;
};
static Context *active;
static t_u64 clockNs;
static unsigned fault;
static bool isShuttingDown(Context *host) { return host->closing; }
static void IOLockLock(void *) { assert(false); }
static void IOLockUnlock(void *) { assert(false); }
static void thread_call_enter(void *) { assert(false); }
static mlan_status bootTimeCallback(t_void *,t_u64 *now) {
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
#include "PeerRenew.inc"
}

extern "C" void peer_gate(orchard_probe *first,orchard_probe *second,t_u64 sampled) {
    using namespace MarvellW8897MlanHost;
    assert(first && second && first->token && first->token<=UINT32_MAX);
    clockNs=sampled;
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
