// SPDX-License-Identifier: MIT
#pragma once
#if !defined(ORCHARD_COLD_SERVICE) || !defined(ORCHARD_COLD_WATCH)
#error "Only the isolated power subscriber uses this adapter"
#endif
#include "ColdJob.hpp"

#ifdef KERNEL
using OrchardPowerBus=orchard::pascal::pmu::PhysicalWords;
#else
struct PowerBus;
using OrchardPowerBus=PowerBus;
#endif

// No personality, matching, user client, activation or power requests.
// The board owner pins this attached service, the original job and all
// its backing objects until free, even on a failed or cancelled enroll.
class OrchardGP106ColdService final : public IOService {
#ifdef KERNEL
    OSDeclareDefaultStructors(OrchardGP106ColdService)
#endif
    using Job=orchard::pascal::copy::ColdJob<OrchardPowerBus>;
    Job *binding_=nullptr;
    bool ended_=false;

    Job *binding() const { return __atomic_load_n(&binding_,__ATOMIC_SEQ_CST); }
    bool ended() const { return __atomic_load_n(&ended_,__ATOMIC_SEQ_CST); }
    void cancel();
public:
    // Serialized by the same off-gate owner as openAndRun().
    [[nodiscard]] bool enroll(Job &);
    [[nodiscard]] bool withdraw(Job &);
    IOReturn powerStateWillChangeTo(IOPMPowerFlags,unsigned long,IOService *) override;
    IOReturn powerStateDidChangeTo(IOPMPowerFlags,unsigned long,IOService *) override;
    bool willTerminate(IOService *,IOOptionBits) override;
    void stop(IOService *) override;
};
