// SPDX-License-Identifier: MIT
#pragma once
#include "CopyCard.hpp"
#include "../../fusion/DomainLease.hpp"

namespace orchard::pascal::copy {
// One per exclusive grant, supplied by the service holding the powered
// provider. ready is the ticket for this engine, private storage, coherent
// DMA and sole scheduler/flush ownership, not a bit read from a register.
// The separate lead grant must be zero during survey. Only this owner
// may publish the ticket afterwards, or confirm reset after revocation.
struct Allocation {
    frame::Device device;
    Hold hold;
    Selection selection;
    uint32_t base;
    uint16_t command;
    unsigned instance;
    const uint64_t &ready, &reset, &lead;
};

class HostDispatch;
class Reservation final : private frame::SurveyFence {
public:
    // Two pairs of readings; 14 PRAMIN visits (at most three stops
    // apiece); eight standalone checks; bind, retire and GET polling.
    static constexpr uint64_t readings=4+14*3+8+2*(channel::Runlist::maxWaits+5)+
                                       (channel::Runlist::maxWaits+1);
    Reservation(Allocation a,const Pool &p,IODeviceMemory &aperture)
        :SurveyFence(aperture),allocation_(a),pool_(p) {}
    Reservation(const Reservation &)=delete;
    Reservation &operator=(const Reservation &)=delete;
    // Must precede any bus-master permission. The provider, aperture,
    // power and scheduler grants remain held until worker cleanup.
    [[nodiscard]] bool survey(uint64_t previous);
private:
    friend class Session;
    friend class Provider;
#ifdef ORCHARD_COLD_JOB
    template<class> friend class ColdJob;
    bool contract(uint64_t) const;
    bool separateOwner(const volatile void *,size_t) const;
#endif
#ifdef ORCHARD_COLD_COPY
    // A copy grant cannot vouch for completion of the power controller.
    uint32_t expectedMarker() const override { return 0; }
#ifdef ORCHARD_NESTED_COPY
    Config sample(IOPCIDevice &) const override;
#endif
#endif
    enum class Phase : unsigned { fresh, reading, verified, failed };
    bool admissible() const;
    bool permitted(uint64_t) const;
    bool resetConfirmed() const;
    bool apartFromTokens(const volatile void *,size_t) const;
    bool allowsSlots(const frame::RouteEvidence &) const override;
    bool intact() const override;
    bool separate(const volatile void *,size_t) const override;
    frame::Device device() const {
        auto d=allocation_.device;
        d.fence=this;
        return d;
    }
    const Allocation allocation_;
    const Pool pool_;
    const void *storage_=this;
    size_t length_=sizeof(*this);
    const Memory *backing_=nullptr;
    const Readbacks *copies_=nullptr;
    const DomainLease<IOMapper> *domain_=nullptr;
    HostDispatch *dispatch_=nullptr;
    frame::Reading size_{};
#ifdef ORCHARD_COLD_COPY
    frame::RouteProbe route;
#endif
    frame::RouteEvidence routes_{};
    frame::Grant grant_{};
    bool system_=false;
    unsigned phase_=unsigned(Phase::fresh);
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
         card_(owner.device(),a_.base,a_.command,*this,memory,a_.hold,copies) {}
    Session(const Session &)=delete;
    Session &operator=(const Session &)=delete;
    [[nodiscard]] Report run(uint32_t tag);
    [[nodiscard]] Recovery releaseAfterReset();
private:
    friend class Provider;
    Report execute(uint32_t tag,const Placement *prepared);
    using Binding=channel::Binding;
    enum class Phase { initial, active, isolated, uncertainPCI, spent };
    bool ready() const;
    bool changeLead(bool enable);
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
