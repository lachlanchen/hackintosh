// SPDX-License-Identifier: MIT
#pragma once
#include "CopySession.hpp"

namespace orchard::pascal::copy {
// A private mapper can lack a registry ID. Require a held qualification
// reference in either case, distinct from power and scheduler grants.
struct Origin {
    uint64_t service, endpoint, mapper;
    const DomainLease<IOMapper> &domain;
};

// Explicit opt-in. An absent or invalid VRAM extent is never permission
// to use host controls, nor may the owner supply DMA addresses.
struct HostGrant { uint64_t generation,ticket; };

// The scheduler already holds the board, coherent DMA and private memory.
// Review the derived placement without sleeping, retaining the pointer or
// calling back into IOKit. Only it can publish the separate bus-lead grant.
class Scheduler {
public:
    virtual bool approve(const Placement &)=0;
protected:
    ~Scheduler()=default;
};

enum class Exit { busy, refused, restored, isolated, retired, failed };
struct Result {
    Exit provider;
    Report job;
    bool copied() const { return provider==Exit::restored && job.complete(); }
};

// One wired object per power epoch. The caller pins the four OSObjects
// through entry and keeps this object, domain, memory, readbacks and grant words
// alive through a confirmed release, including across external reset.
class Provider final {
public:
    Provider(Origin,Allocation,const Pool &,IODeviceMemory &,Memory &,Readbacks &);
    Provider(Origin,Allocation,HostGrant,IODeviceMemory &,Memory &,Readbacks &);
    Provider(const Provider &)=delete;
    Provider &operator=(const Provider &)=delete;
    [[nodiscard]] Result run(Scheduler &,uint64_t previous,uint32_t tag);
    // Only the separate power/reset owner may end an isolated job.
    [[nodiscard]] Exit releaseAfterReset();
private:
    enum class State : unsigned { fresh, running, decode, dma, spent };
    bool claim(State);
    Exit finish(State,Exit);
    bool attached() const;
    bool exact(uint16_t) const;
    bool closed() const;
    bool changeDecode(bool);
    void pin();
    void drop();
    Exit close(bool);
    Report review(Scheduler &,uint64_t,uint32_t);
    Exit release(const Report &);
    const Origin origin_;
    Reservation reservation_;
    Session session_;
    unsigned state_=unsigned(State::fresh);
};
}
