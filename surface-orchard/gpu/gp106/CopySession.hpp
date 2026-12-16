// SPDX-License-Identifier: MIT
#pragma once
#include "CopyCard.hpp"

namespace orchard::pascal::copy {
// One per exclusive grant, supplied by the service holding the powered
// provider. ready is the ticket for this engine, private VRAM, coherent
// DMA and sole scheduler/flush ownership, not a bit read from a register.
// Only that service may publish reset after revocation and hardware reset.
struct Allocation {
    frame::Device device;
    Hold hold;
    Selection selection;
    uint32_t base;
    uint16_t command;
    unsigned instance;
    const uint64_t &ready, &reset;
};

class Reservation final {
public:
    Reservation(Allocation a,const Pool &p):allocation_(a),pool_(p) {}
    Reservation(const Reservation &)=delete;
    Reservation &operator=(const Reservation &)=delete;
private:
    friend class Session;
    const Allocation allocation_;
    const Pool pool_;
    uintptr_t consumer_=0;
};

struct Report {
    Outcome transfer;
    IOReturn setup, cleanup;
    bool complete() const {
        return transfer==Outcome::copied && setup==kIOReturnSuccess && cleanup==kIOReturnSuccess;
    }
};
struct Recovery {
    Card::Cleanup bar;
    IOReturn dma;
};

// Single sleepable worker. Keep the allocation, memory and readbacks
// wired and distinct until a normal retirement or confirmed reset.
class Session final : private BoardLease {
public:
    Session(Reservation &owner,Memory &memory,Readbacks &copies)
        :owner_(owner),a_(owner.allocation_),memory_(memory),copies_(copies),
         card_(a_.device,a_.base,a_.command,*this,memory,a_.hold,copies) {}
    Session(const Session &)=delete;
    Session &operator=(const Session &)=delete;
    [[nodiscard]] Report run(const frame::Reading &,const frame::RouteEvidence &,uint32_t tag);
    [[nodiscard]] Recovery releaseAfterReset();
private:
    using Binding=channel::Binding;
    enum class Phase { initial, active, isolated, spent };
    bool ready() const;
    bool admits(const volatile void *,size_t) const override;
    bool held(const Binding &,const Placement &) const override;
    bool synchronize(const Binding &,const Placement &,const status::Sample &,Observation &) override;
    void isolate(const Binding &) override;
    bool resetConfirmed(const Binding &) const override;
    Reservation &owner_;
    const Allocation &a_;
    Memory &memory_;
    Readbacks &copies_;
    Card card_;
    Binding id_{};
    uint64_t ordinal_=0;
    Phase phase_=Phase::initial;
};
}
