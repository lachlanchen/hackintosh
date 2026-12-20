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
    unsigned count=1;
    const bool *value=kOSBooleanTrue;
    unsigned getCount() const { return count; }
    const bool *getObject(const char *key) const {
#ifdef ORCHARD_CHANNEL_MAP
        assert(!std::strcmp(key,"ReadPolicyAndStationTimeOnce"));
#else
        assert(!std::strcmp(key,"ReadDualChannelPolicyOnce"));
#endif
        return value;
    }
};
static OSDictionary *validDictionary;
#define OSDynamicCast(t,obj) ((obj)==validDictionary ? validDictionary : nullptr)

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
