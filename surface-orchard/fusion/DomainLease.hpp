// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

namespace orchard {
// An iommu-parent may be a live IOMapper that has never joined a registry
// plane. The copyProperty reference protects each caller; this additional
// retain prevents address reuse between opens. Neither reference is exported.
template<class T> class DomainLease final {
    T *held_=nullptr;
    bool claimed_=false, retired_=false;
    uint64_t registry_=0;
public:
    DomainLease()=default;
    DomainLease(const DomainLease &)=delete;
    DomainLease &operator=(const DomainLease &)=delete;
    bool live() const {
        return __atomic_load_n(&held_,__ATOMIC_ACQUIRE) &&
               !__atomic_load_n(&retired_,__ATOMIC_ACQUIRE);
    }
    bool records(uint64_t id) const { return live() && registry_==id; }
    // Always pass an independently retained object, never a borrowed load
    // from held_. A matching positive registry ID alone is insufficient.
    bool same(T &current) const {
        return __atomic_load_n(&held_,__ATOMIC_ACQUIRE)==&current &&
               current.getRegistryEntryID()==registry_ && live();
    }
    bool acquire(T &current) {
        if (__atomic_exchange_n(&claimed_,true,__ATOMIC_ACQ_REL) ||
            __atomic_load_n(&retired_,__ATOMIC_ACQUIRE)) return false;
        current.retain();
        registry_=current.getRegistryEntryID();
        // Pair with retire's exchange even when it removed a null pointer.
        // A release store alone can miss a concurrent retirement, leaving
        // both callers believing the other side will drop this retain.
        (void)__atomic_exchange_n(&held_,&current,__ATOMIC_ACQ_REL);
        if (same(current)) return true;
        retire();
        return false;
    }
    void retire() {
        __atomic_store_n(&retired_,true,__ATOMIC_RELEASE);
        auto old=__atomic_exchange_n(&held_,static_cast<T *>(nullptr),__ATOMIC_ACQ_REL);
        if (old) old->release();
    }
};
}
