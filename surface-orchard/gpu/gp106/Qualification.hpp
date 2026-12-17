#pragma once
#include "MapperTrial.hpp"

namespace orchard {
// XNU can publish kUnknown (1) and kHasMapper (2) before it publishes
// a mapper pointer. Never wait for initialization from a PCI request.
struct MapperBinding {
    uintptr_t system;
    bool ready(uintptr_t current) const {
        return system && !(system&3) && system==current;
    }
    bool bound(uintptr_t current,uintptr_t selected,uintptr_t parent) const {
        return ready(current) && selected && !(selected&3) && selected!=system && selected==parent;
    }
};

// No transition back to Waiting, even on a failed request. Do not use IORegistry
// properties for synchronization: the two calls can arrive on separate threads.
class Qualification {
    enum Stage : unsigned { Waiting, Checking, Ready, ReadyIntxDisabled, Spent };
    unsigned stage=Waiting;
    bool move(unsigned from, unsigned to) {
        return __atomic_compare_exchange_n(&stage,&from,to,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
    }
public:
    bool beginIdentity() { return move(Waiting,Checking); }
#ifdef ORCHARD_BOARD_AUDIT
    // Same atomic word as identification. Only an untouched service can
    // surrender access and there is no transition back to Waiting.
    bool declineUnused() { return move(Waiting,Spent); }
#endif
    static bool confirmed(const Evidence &e, Config afterClose) {
        return dmaIdle(e.initial) && same(e.initial,afterClose) && e.changed && e.restored &&
               e.read && e.boot0==0x136000a1;
    }
    // Only the owner of beginIdentity may call this, after publishing all evidence.
    bool finishIdentity(const Evidence &e, Config afterClose, bool published) {
        bool ready=published && confirmed(e,afterClose);
        Stage next=e.initial.command ? ReadyIntxDisabled : Ready;
        return move(Checking,ready ? next : Spent) && ready;
    }
    bool beginMemory(Config &expected) {
        unsigned seen=__atomic_load_n(&stage,__ATOMIC_ACQUIRE);
        if ((seen!=Ready && seen!=ReadyIntxDisabled) || !move(seen,Spent)) return false;
        expected={true,static_cast<uint16_t>(seen==Ready ? 0 : 0x400),0};
        return true;
    }
};
}
