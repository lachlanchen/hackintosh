#pragma once
#include "MapperTrial.hpp"

namespace orchard {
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
