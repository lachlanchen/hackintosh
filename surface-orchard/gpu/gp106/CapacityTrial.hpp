// SPDX-License-Identifier: MIT
#pragma once
#include "FrameProbe.hpp"

namespace orchard::pascal::frame {
// Retain registry lifetimes, never a borrowed provider pointer, across
// the end of the training-memory check and a separate capacity request.
struct Receipt {
    Config initial;
    uint64_t endpoint, mapper, generation;
    bool valid() const {
        return dmaIdle(initial) && endpoint && mapper && endpoint!=mapper && generation;
    }
};

class CapacityGate final {
    enum : unsigned { closed, publishing, available, spent };
    unsigned state=closed;
    Receipt saved{};
public:
    CapacityGate()=default;
    CapacityGate(const CapacityGate &)=delete;
    CapacityGate &operator=(const CapacityGate &)=delete;
    bool arm(Receipt value,bool released) {
        unsigned before=closed;
        if (!__atomic_compare_exchange_n(&state,&before,publishing,false,__ATOMIC_ACQ_REL,
                                         __ATOMIC_ACQUIRE)) return false;
        const bool ok=released && value.valid();
        if (ok) saved=value;
        __atomic_store_n(&state,ok ? available : spent,__ATOMIC_RELEASE);
        return ok;
    }
    bool take(Receipt &out) {
        unsigned before=available;
        if (!__atomic_compare_exchange_n(&state,&before,spent,false,__ATOMIC_ACQ_REL,
                                         __ATOMIC_ACQUIRE)) return false;
        out=saved;
        return true;
    }
};

// One fixed read-only measurement. Keep PCI recovery independent from
// mapper lifetime: after losing the mapper it can still be necessary to
// restore *our* decode bit on the exact same live D0 device.
template<class Bus> const char *readCapacity(Bus &bus,Receipt receipt,Capacity &out) {
    const auto initial=receipt.initial;
    const Config decoding{true,static_cast<uint16_t>(initial.command|2),0};
    if (!receipt.valid() || !same(initial,bus.pciState(receipt.endpoint)))
        return "endpoint-not-idle";
    if (!bus.open()) return "provider-busy";
    Capacity result{};
    auto attempt=[&]() -> const char * {
        uint32_t base=0;
        if (!same(initial,bus.pciState(receipt.endpoint)) || !bus.pin(receipt,base) ||
            !base || (base&0xffffffu) || !bus.bound(receipt) ||
            !same(initial,bus.pciState(receipt.endpoint))) return "ownership-not-confirmed";
        if (bus.memoryEnable(true)) return "decode-already-held";
        bool ok=false;
        if (same(decoding,bus.pciState(receipt.endpoint)) && bus.bound(receipt)) {
            Reading data{};
            const Lease lease{receipt.generation,0,base,decoding.command};
            ok=bus.read(lease,data) && data.first.generation==receipt.generation &&
               data.first.ordinal==1 && capacity(data.first,data.second,result) &&
               bus.bound(receipt);
        }
        const auto after=bus.pciState(receipt.endpoint);
        if (same(decoding,after)) bus.memoryEnable(false);
        else if (!same(initial,after)) return "restore-not-confirmed";
        if (!same(initial,bus.pciState(receipt.endpoint))) return "restore-not-confirmed";
        return ok && same(decoding,after) && bus.bound(receipt) ? nullptr : "size-not-confirmed";
    };
    const char *error=attempt();
    bus.close();
    if (!same(initial,bus.pciState(receipt.endpoint))) return "final-state-not-confirmed";
    if (error) return error;
    if (!bus.released(receipt)) return "release-not-confirmed";
    out=result;
    return nullptr;
}
}
