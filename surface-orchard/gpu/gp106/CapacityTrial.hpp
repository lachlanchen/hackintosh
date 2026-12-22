// SPDX-License-Identifier: MIT
#pragma once
#ifdef ORCHARD_BOOT_LIMITS
#include "BootLimits.h"
#endif
#include "FrameProbe.hpp"
#ifdef ORCHARD_DOMAIN_LEASE
#include "../../fusion/DomainLease.hpp"
#endif

namespace orchard::pascal::frame {
// A lease belongs to the enclosing service, never to an individual open.
// An ID of zero alone is not evidence of a shared lifetime.
struct Receipt {
    Config initial;
    uint64_t endpoint, mapper, generation;
#ifdef ORCHARD_DOMAIN_LEASE
    const orchard::DomainLease<IOMapper> *domain=nullptr;
#endif
    bool valid() const {
#ifdef ORCHARD_DOMAIN_LEASE
        return dmaIdle(initial) && endpoint && endpoint!=mapper && generation &&
               domain && domain->records(mapper);
#else
        return dmaIdle(initial) && endpoint && mapper && endpoint!=mapper && generation;
#endif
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
#ifdef ORCHARD_DOMAIN_LEASE
        if (!saved.valid()) return false;
#endif
        out=saved;
        return true;
    }
};

#ifdef ORCHARD_INVENTORY_ONLY
struct InventoryResult {
    Observation state;
    unsigned present,unshared;
    Capacity size;
#ifdef ORCHARD_ENGINE_PATHS
    uint32_t paths=0;
#endif
};
template<class Bus> bool observe(Bus &bus,Lease lease,InventoryResult &result) {
    Survey r{};
    if (!bus.read(lease,r)) return false;
#ifdef ORCHARD_ENGINE_PATHS
    if (r.state==Observation::NeedsInit ? r.paths!=0 : !orchard_paths_valid(r.paths,r.present)) return false;
#endif
    if (r.state==Observation::NeedsInit || r.state==Observation::UnknownTable) {
        auto empty=[](Sample s) { return !s.generation && !s.ordinal && !s.boot0 && !s.sizeWord; };
        if (r.present || r.unshared || !empty(r.size.first) || !empty(r.size.second)) return false;
    } else if (r.state!=Observation::Complete || !r.present ||
               r.present>=(1u<<top::copies) || (r.unshared&~r.present) ||
               r.size.first.generation!=lease.generation || r.size.first.ordinal!=1 ||
               !capacity(r.size.first,r.size.second,result.size)) return false;
    result.state=r.state;
    result.present=r.present;
    result.unshared=r.unshared;
#ifdef ORCHARD_ENGINE_PATHS
    result.paths=r.paths;
#endif
    return true;
}
using Measurement=InventoryResult;
#ifdef ORCHARD_BOARD_WINDOW
// Do not read a ROM as part of the inventory. Only a completed,
// released NeedsInit observation can arm a separate board request.
inline bool boardEligible(const Measurement &result) {
#ifdef ORCHARD_ENGINE_PATHS
    if (result.paths) return false;
#endif
    return result.state==Observation::NeedsInit && !result.present && !result.unshared &&
           !result.size.nominal && !result.size.addressable;
}

#ifdef ORCHARD_PMU_STATUS
template<class Bus> bool observe(Bus &bus,Lease lease,pmu::Status &result) {
    return bus.readPower(lease,result) && orchard_power_reason(result.word);
}
#endif
template<class Bus> bool observe(Bus &bus,Lease lease,BoardEvidence &result) {
    if (!bus.readBoard(lease,result)) return false;
    switch (result.state) {
    case BoardStatus::Layout:
#ifdef ORCHARD_BOOT_LIMITS
        if (!orchard_boot_blocks(result.initBlocks,result.combinedBlocks,result.preos)) return false;
#ifdef ORCHARD_PMU_WINDOW
        if (!pmu::valid(result.power,result.initBlocks,result.combinedBlocks,result.preos)) return false;
#endif
#endif
        return result.version && result.version!=UINT32_MAX && result.images && result.images<=8;
    case BoardStatus::Shadowed:
    case BoardStatus::Unrecognized:
    case BoardStatus::NoHeader:
#ifdef ORCHARD_BOOT_LIMITS
        if (result.initBlocks || result.combinedBlocks) return false;
#ifdef ORCHARD_PMU_WINDOW
        if (result.power.state!=pmu::State::unknown || result.power.imem || result.power.dmem) return false;
#endif
#endif
        return !result.version && !result.images && !result.preos;
    default:
        // Includes a changed DEVINIT bit after the previous observation.
        return false;
    }
}
#endif
#else
using Measurement=Capacity;
#endif

// One fixed read-only measurement. Keep PCI recovery independent from
// mapper lifetime: after losing the mapper it can still be necessary to
// restore *our* decode bit on the exact same live D0 device.
#ifdef ORCHARD_BOARD_AUDIT
template<class Bus, class Evidence> const char *readCapacity(Bus &bus,Receipt receipt,Evidence &out,
                                                            BoardAudit *audit=nullptr) {
#elif defined(ORCHARD_BOARD_WINDOW)
template<class Bus, class Evidence> const char *readCapacity(Bus &bus,Receipt receipt,Evidence &out) {
#else
template<class Bus> const char *readCapacity(Bus &bus,Receipt receipt,Measurement &out) {
    using Evidence=Measurement;
#endif
    const auto initial=receipt.initial;
    const Config decoding{true,static_cast<uint16_t>(initial.command|2),0};
    if (!receipt.valid() || !same(initial,bus.pciState(receipt.endpoint)))
        return "endpoint-not-idle";
    if (!bus.open()) return "provider-busy";
    Evidence result{};
    auto attempt=[&]() -> const char * {
        uint32_t base=0;
        if (!same(initial,bus.pciState(receipt.endpoint)) || !bus.pin(receipt,base) ||
            !base || (base&0xffffffu) || !bus.bound(receipt) ||
            !same(initial,bus.pciState(receipt.endpoint))) return "ownership-not-confirmed";
#ifdef ORCHARD_WORD_REVIEW
        const auto request=bus.changeDecode(receipt,true);
        if (request==WordChange::denied) return "ownership-not-confirmed";
        const bool accepted=request==WordChange::confirmed;
#else
        constexpr bool accepted=true;
        if (bus.memoryEnable(true)) return "decode-already-held";
#endif
        bool ok=false;
        if (accepted && same(decoding,bus.pciState(receipt.endpoint)) && bus.bound(receipt)) {
            const Lease lease{receipt.generation,0,base,decoding.command};
#ifdef ORCHARD_INVENTORY_ONLY
            ok=observe(bus,lease,result) && bus.bound(receipt);
#else
            Reading data{};
            ok=bus.read(lease,data) && data.first.generation==receipt.generation &&
               data.first.ordinal==1 && capacity(data.first,data.second,result) &&
               bus.bound(receipt);
#endif
        }
        const auto after=bus.pciState(receipt.endpoint);
        if (same(decoding,after)) {
#ifdef ORCHARD_WORD_REVIEW
            if (bus.changeDecode(receipt,false)!=WordChange::confirmed) return "restore-not-confirmed";
#else
            bus.memoryEnable(false);
#endif
        }
        else if (!same(initial,after)) return "restore-not-confirmed";
        if (!same(initial,bus.pciState(receipt.endpoint))) return "restore-not-confirmed";
        return ok && same(decoding,after) && bus.bound(receipt) ? nullptr : "size-not-confirmed";
    };
    const char *error=attempt();
    bus.close();
#ifdef ORCHARD_BOARD_AUDIT
    // Check the post-close state even on an unsuccessful observation.
    // A clean observation never converts a failed attempt into a success.
    if (audit) {
        audit->closed=true;
        audit->restored=same(initial,bus.pciState(receipt.endpoint));
        audit->released=audit->restored && bus.released(receipt);
        if (!audit->restored) return "final-state-not-confirmed";
        if (error) return error;
        if (!audit->released) return "release-not-confirmed";
        out=result;
        return nullptr;
    }
#endif
    if (!same(initial,bus.pciState(receipt.endpoint))) return "final-state-not-confirmed";
    if (error) return error;
    if (!bus.released(receipt)) return "release-not-confirmed";
    out=result;
    return nullptr;
}
}
