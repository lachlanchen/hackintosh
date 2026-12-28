// SPDX-License-Identifier: MIT
#pragma once
#include "PowerVisit.hpp"
#include <IOKit/pci/IOPCIDevice.h>

// Kernel-only, no automatic request, matching personality or user client.
// A serialized off-gate caller owns both arguments across each call.
// observe() owns registration through cleanup. A split-phase caller must
// finish every successful enrollment, including a timeout.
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
    uint64_t began=0, lastPoll=0;
    alignas(8) uint64_t receipt=0;
    bool advance(Phase before,Phase after);
    static Phase power(IOPMPowerFlags,unsigned long);
    bool matches(IOService *);
    bool offGate();
    void cancel();
    void unpin(IOPCIDevice &);
public:
    [[nodiscard]] Visit::Result observe(IOPCIDevice &,orchard::pascal::pmu::Status &);
    [[nodiscard]] bool enroll(IOPCIDevice &);
    // Only the serialized worker polls. Failed clock samples are terminal;
    // a caller polling before a callback must not renew the transaction.
    enum class Poll { waiting, ready, refused };
    [[nodiscard]] Poll poll();
    bool ready() { return poll()==Poll::ready; }
    [[nodiscard]] Visit::Result finish(IOPCIDevice &,orchard::pascal::pmu::Status &);
    IOReturn powerStateWillChangeTo(IOPMPowerFlags,unsigned long,IOService *) override;
    IOReturn powerStateDidChangeTo(IOPMPowerFlags,unsigned long,IOService *) override;
    bool willTerminate(IOService *,IOOptionBits) override;
    void stop(IOService *) override;
};
