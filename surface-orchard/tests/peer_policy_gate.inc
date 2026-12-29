// SPDX-License-Identifier: GPL-2.0-only
#include "PeerPump.hpp"
enum { kIOReturnNotPrivileged=7, kIOReturnExclusiveAccess=8, kIOClientPrivilegeAdministrator=9 };
static unsigned policyUid;
static bool policyAdmin, policyAC;
static unsigned kauth_getuid() { return policyUid; }
static bool stationAC() { return policyAC; }
static unsigned current_task() { return 17; }
struct IOUserClient {
    static int clientHasPrivilege(unsigned task,unsigned privilege) {
        assert(task==17 && privilege==kIOClientPrivilegeAdministrator);
        return policyAdmin ? kIOReturnSuccess : kIOReturnNotPrivileged;
    }
};
static const bool trueValue=true;
static const bool *const kOSBooleanTrue=&trueValue;
struct OSDictionary : OSObject {
#ifdef ORCHARD_PEER_LATE
    bool late=false;
#endif
    unsigned count=1;
    const bool *value=kOSBooleanTrue;
    unsigned getCount() const { return count; }
    const bool *getObject(const char *key) const {
#ifdef ORCHARD_PEER_LATE
        if (!std::strcmp(key,"StartSurfacePeerOnce")) return late ? value : nullptr;
        assert(!std::strcmp(key,"ReadPolicyAndStationTimeOnce"));
        if (late) return nullptr;
#elif defined(ORCHARD_CHANNEL_MAP)
        assert(!std::strcmp(key,"ReadPolicyAndStationTimeOnce"));
#else
        assert(!std::strcmp(key,"ReadDualChannelPolicyOnce"));
#endif
        return value;
    }
};
static OSDictionary *validDictionary;
#define OSDynamicCast(t,obj) ((obj)==validDictionary ? validDictionary : nullptr)

#ifdef ORCHARD_PEER_LATE
static void allowPeer(OrchardPeerPump *p) {
    OSDictionary d;
    d.late=true;
    policyAC=policyAdmin=true;
    policyUid=0;
    validDictionary=&d;
#ifdef ORCHARD_PEER_WAKE
    assert(p->setProperties(&d)==kIOReturnNotReady && !p->pendingStart());
    stationJob={};
    p->stationWorker(&stationJob,true);
#endif
    assert(!p->pendingStart() && p->setProperties(&d)==kIOReturnSuccess);
    assert(p->pendingStart() && !p->takePolicy());
    assert(p->setProperties(&d)==kIOReturnExclusiveAccess);
#ifdef ORCHARD_PEER_WAKE
    assert(stationJob.turns==1 && stationJob.pending && !scheduled->pending);
    stationJob.pending=false;
#endif
    d.late=false;
    assert(p->setProperties(&d)==kIOReturnNotReady);
    validDictionary=nullptr;
}

static void lateGate() {
#ifdef ORCHARD_PEER_WAKE
    for (unsigned i=0;i<64;++i) {
        Scenario s;
        auto *p=OrchardPeerPump::install(&s.c);
        OSDictionary d;
        d.late=true;
        validDictionary=&d;
        policyAC=policyAdmin=true;
        policyUid=0;
        now=1000000;
        stationJob={};
        stationJob.pending=bool(i&1);
        p->stationWorker(&stationJob,true);
        assert(!stationJob.turns);
        if (i<2) {
            assert(p->setProperties(&d)==kIOReturnSuccess);
            assert(stationJob.pending && stationJob.turns==1 && !scheduled->pending);
            p->abandonStart(p->pendingStart());
            assert(p->setProperties(&d)==kIOReturnExclusiveAccess && stationJob.turns==1);
        } else if (i==2) {
            TestCall wrong{};
            p->stationWorker(&wrong,true);
            assert(p->setProperties(&d)==kIOReturnNotReady);
        } else {
            // Either teardown wins before admission or exactly one wake
            // lands before cancellation. No call allowed after retirement.
            std::thread closing([&]{ p->stationWorker(&stationJob,false); });
            const auto rc=p->setProperties(&d);
            closing.join();
            assert((rc==kIOReturnSuccess && stationJob.turns==1) ||
                   (rc==kIOReturnNotReady && !stationJob.turns));
        }
        p->stationWorker(&stationJob,false);
        stationJob.pending=false;
        p->stationWorker(&stationJob,true);
        assert(p->setProperties(&d)==kIOReturnNotReady && !stationJob.pending && !scheduled->pending);
        validDictionary=nullptr;
        p->detach(&s.c);
        p->release();
    }
    puts("Peer handoff: existing station call queued once, duplicates and retired workers refused.");
#endif
    for (unsigned i=0;i<64;++i) {
        Scenario s;
        auto *p=OrchardPeerPump::install(&s.c);
        assert(p && !p->pendingStart());
        assert(!p->prime(&s.c,&s.host) && !p->arm(&s.c,&s.host,21) && !scheduled->pending);
        OSDictionary d;
        d.late=true;
        validDictionary=&d;
        policyUid=501;
        policyAdmin=policyAC=true;
        assert(p->setProperties(&d)==kIOReturnNotPrivileged);
        policyUid=0;
        policyAC=false;
        assert(p->setProperties(&d)==kIOReturnNotReady && !p->pendingStart());
        allowPeer(p);
        assert(!scheduled->pending);
        if (i%2) now+=5000000000ULL; else --now;
        assert(!p->prime(&s.c,&s.host) && !p->pendingStart());
        now=100000;
        assert(!p->arm(&s.c,&s.host,21) && !scheduled->pending);
        p->detach(&s.c);
        p->release();
    }
    assert(!scheduled && !pumpLocks && !objects);
    puts("Attended peer: no startup on power/join, expired and reversed grants refused.");
}
#endif

static void policyGate() {
    for (unsigned i=0;i<64;++i) {
        Scenario s;
        auto *p=OrchardPeerPump::install(&s.c);
        assert(p && !scheduled->pending && !p->takePolicy());
        OSDictionary d;
        validDictionary=&d;
        now=1000000;
        policyAC=true;
        policyAdmin=true;
        policyUid=501;
        assert(p->setProperties(&d)==kIOReturnNotPrivileged);
        policyUid=0;
        policyAdmin=false;
        assert(p->setProperties(&d)==kIOReturnNotPrivileged);
        policyAdmin=true;
        assert(p->setProperties(nullptr)==kIOReturnUnsupported);
        assert(p->setProperties(&s.c)==kIOReturnUnsupported);
        d.count=2;
        assert(p->setProperties(&d)==kIOReturnUnsupported);
        d.count=1;
        d.value=nullptr;
        assert(p->setProperties(&d)==kIOReturnUnsupported);
        d.value=kOSBooleanTrue;
        policyAC=false;
        assert(p->setProperties(&d)==kIOReturnNotReady);
        policyAC=true;
        now=0;
        assert(p->setProperties(&d)==kIOReturnNotReady);
        now=UINT64_MAX;
        assert(p->setProperties(&d)==kIOReturnNotReady && !p->takePolicy());
        now=1000000;
        std::atomic<unsigned> accepted{0},taken{0};
        auto request=[&] {
            const auto rc=p->setProperties(&d);
            if (rc==kIOReturnSuccess) ++accepted; else assert(rc==kIOReturnExclusiveAccess);
        };
        std::thread other(request);
        request();
        other.join();
        assert(accepted==1 && !scheduled->pending);
        if (i%2) assert(p->willTerminate(&s.c,1));
        auto poll=[&] {
            const auto stamp=p->takePolicy();
            if (stamp) { assert(stamp==now); ++taken; }
        };
        std::thread work(poll);
        poll();
        work.join();
        assert(taken==1-i%2 && !p->takePolicy() && !scheduled->pending);
        assert(p->setProperties(&d)==(i%2 ? kIOReturnNotReady : kIOReturnExclusiveAccess));
        validDictionary=nullptr;
        p->detach(&s.c);
        p->release();
    }
    assert(!scheduled && !pumpLocks && !objects);
    puts("DRCS owner: administrator, dictionary and AC gates, 64 simultaneous claims and drains.");
}
