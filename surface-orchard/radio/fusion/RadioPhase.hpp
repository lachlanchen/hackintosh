// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdint.h>

namespace orchard::fusion {
// A failed open, a lifecycle change or an incomplete close consumes the
// test. A controller which retains its mapper must keep the same one.
struct RadioPhase {
    enum State : unsigned { idle, checking, committing, released, attaching, expired, claiming, confirmed };
    uint64_t epoch=1;
    bool live() const { return __atomic_load_n(&epoch,__ATOMIC_ACQUIRE)==1; }
    void invalidate() {
        __atomic_store_n(&epoch,0,__ATOMIC_RELEASE);
        __atomic_store_n(&state,expired,__ATOMIC_RELEASE);
    }
    bool begin() { return change(idle,checking); }
    bool finish(uint64_t endpoint,uint64_t parent) {
        if (!change(checking,committing)) return false;
        if (!endpoint || parent==endpoint || parent==UINT64_MAX) {
            invalidate();
            return false;
        }
        pci=endpoint;
        mapper=parent;
        return change(committing,released);
    }
    bool attach(uint64_t endpoint,uint64_t parent) {
        return change(released,attaching) && endpoint==pci && parent==mapper && live();
    }
    bool claimMapped(uint64_t endpoint,uint64_t parent) {
        if (!change(released,claiming)) return false;
        if (endpoint!=pci || parent!=mapper) {
            invalidate();
            return false;
        }
        return change(claiming,confirmed);
    }
    // A provider can replace iommu-selection with a retained mapper on
    // first open. Only the original gate can attest to that transition.
    bool mapped(uint64_t endpoint,uint64_t parent,bool claimed) const {
        const unsigned expected=claimed ? confirmed : released;
        return live() && __atomic_load_n(&state,__ATOMIC_ACQUIRE)==expected &&
               endpoint==pci && parent==mapper && parent!=UINT64_MAX &&
               __atomic_load_n(&state,__ATOMIC_ACQUIRE)==expected && live();
    }
private:
    uint64_t pci=0,mapper=0;
    unsigned state=idle;
    bool change(unsigned from,unsigned to) {
        return live() && __atomic_compare_exchange_n(&state,&from,to,false,
            __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE) && live();
    }
};
}
