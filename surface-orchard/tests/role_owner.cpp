// SPDX-License-Identifier: GPL-2.0-only
// The matching MLAN worker is exercised separately in peer_profile.c.
#include <cassert>
#include <cstdio>
#include <cstring>
extern "C" {
#include "mlan.h"
#include "PeerSecondaryHost.h"
}

namespace {
struct Context {
    orchard_secondary secondary;
    void *adapter;
    unsigned *mainCall,*networkCall;
    t_u32 initComplete,initStatus;
    bool stopping;
};
Context host;
static bool isShuttingDown(const Context *h) { return h->stopping; }
static void thread_call_enter(unsigned *p) { assert(p); ++*p; }
#include "RoleOwner.inc"
}

int orchard_host_secondary_start(orchard_secondary *op,void *adapter,void (*done)(void *,int))
{
    assert(op==&host.secondary && !op->armed && done);
    if (!adapter) return 0;
    op->armed=1;
    op->owner=static_cast<decltype(op->owner)>(adapter);
    op->host=&host;
    op->notify=done;
    return 1;
}

int main()
{
    unsigned accepted=0,rejected=0;
    const t_u8 address[]={2,9,7,4,1,5};
    for (unsigned shared=0;shared<2;++shared) for (unsigned fault=0;fault<=16;++fault) {
        unsigned main=0,network=0;
        host={};
        host.adapter=fault==1 ? nullptr : &host.adapter;
        host.mainCall=fault==2 ? nullptr : &main;
        host.networkCall=fault==3 ? nullptr : &network;
        host.stopping=fault==4;
        assert(!roleConfirmed(&host));
        const auto status=completionInit(&host,fault==5 ? MLAN_STATUS_FAILURE : MLAN_STATUS_SUCCESS);
        if (fault && fault<=5) {
            assert(status==MLAN_STATUS_FAILURE && !main && !network && !roleConfirmed(&host));
            ++rejected;
            continue;
        }
        assert(status==MLAN_STATUS_SUCCESS && main==1 && !network && !roleConfirmed(&host));
        auto &op=host.secondary;
        op.issued=op.completed=3;
        op.verified=op.finished=1;
        op.shared=shared;
        memcpy(op.original[0],address,6);
#ifdef ORCHARD_LOCAL_ROLE
        memcpy(op.local,address,6);
        op.local[5]^=1;
        memcpy(op.original[1],shared ? address : op.local,6);
        if (shared) op.issued=op.completed=5;
#endif
        switch (fault) {
        case 6: op.owner=nullptr; break;
        case 7: op.verified=0; break;
        case 8: op.finished=0; break;
        case 9: op.failed=1; break;
        case 10: --op.completed; break;
        case 11: ++op.issued; break;
        case 12: op.shared=2; break;
        case 13: orchard_secondary_cancel(&op); break;
        case 14: host.stopping=true; break;
        case 15: host.adapter=nullptr; break;
        }
        op.notify(op.host,fault!=16);
        if (fault) {
            assert(!network && !roleConfirmed(&host));
            ++rejected;
            continue;
        }
        assert(network==1 && roleConfirmed(&host,address));
        for (unsigned i=0;i<6;++i) {
            op.original[0][i]^=1;
            assert(!roleConfirmed(&host,address));
            op.original[0][i]^=1;
        }
        orchard_secondary_cancel(&op);
        assert(!roleConfirmed(&host,address));
        ++accepted;
    }
    printf("Role host: %u notifications, %u refusals and 12 address changes. Synthetic only.\n",
           accepted,rejected);
}
