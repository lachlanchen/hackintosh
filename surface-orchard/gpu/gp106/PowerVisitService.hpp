// SPDX-License-Identifier: MIT
#pragma once
#include "PowerVisit.hpp"
#include <IOKit/pci/IOPCIDevice.h>

// Kernel-only, no automatic request, matching personality or user client.
// One serialized off-gate owner pins both objects through deregistration.
// After enroll(), finish() also closes a missing or cancelled receipt.
// An unconfirmed deregistration must keep both pins.
class OrchardGP106PowerVisit final : public IOService {
#ifdef KERNEL
    OSDeclareDefaultStructors(OrchardGP106PowerVisit)
#endif
    using Visit=orchard::pascal::frame::PowerVisit;
    Visit visit;
    enum Phase : unsigned { fresh, adding, waiting, initial, on, confirmed, working, cancelled, done };
    unsigned phase=fresh;
    IOPCIDevice *provider_=nullptr;
    bool registered=false;
    bool advance(Phase before,Phase after);
    static Phase power(IOPMPowerFlags,unsigned long);
    bool matches(IOService *);
    bool offGate();
    void cancel();
public:
    [[nodiscard]] bool enroll(IOPCIDevice &);
    bool ready() const { return __atomic_load_n(&phase,__ATOMIC_ACQUIRE)==confirmed; }
    [[nodiscard]] Visit::Result finish(IOPCIDevice &,orchard::pascal::pmu::Status &);
    IOReturn powerStateWillChangeTo(IOPMPowerFlags,unsigned long,IOService *) override;
    IOReturn powerStateDidChangeTo(IOPMPowerFlags,unsigned long,IOService *) override;
    bool willTerminate(IOService *,IOOptionBits) override;
    void stop(IOService *) override;
};
