// SPDX-License-Identifier: MIT
#pragma once
#include "CopySession.hpp"
#include "PowerDrain.hpp"
#ifdef ORCHARD_COLD_COPY
#include "ColdTicket.hpp"
#endif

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

// Issued by the board owner, not by reading an idle FIFO. The route and
// channel count must be known independently before opening the provider.
// One such dispatch per ticket; keep it alive until the provider retires.
class HostDispatch final : private Scheduler {
    friend class Provider;
    friend class Reservation;
    friend class Session;
public:
#ifdef ORCHARD_COLD_COPY
    HostDispatch(HostGrant job,route::Assignment assignment,ColdTicket &ticket,uint64_t &lead,
                 IOPCIDevice &parent,IOService &owner)
        :job_(job),assignment_(assignment),post_(ticket.take(cold_)),lead_(lead),
         parent_(parent),owner_(owner),power_(ticket.power_),issued_(nowNs()),last_(issued_) {}
#else
    HostDispatch(HostGrant job,route::Assignment assignment,const frame::AfterInit &post,uint64_t &lead,
                 IOPCIDevice &parent,IOService &owner)
        :job_(job),assignment_(assignment),post_(post),lead_(lead),
         parent_(parent),owner_(owner),issued_(nowNs()),last_(issued_) {}
#endif
    HostDispatch(const HostDispatch &)=delete;
    HostDispatch &operator=(const HostDispatch &)=delete;
#ifdef ORCHARD_COLD_COPY
    friend class orchard::pascal::ColdTicket;
#else
    // The interested driver pins both services until after worker and
    // callback drain. Forward will-change only for the original provider.
    [[nodiscard]] unsigned willChange(const IOService *source);
    void invalidate() { power_.retire(); }
#endif
private:
#ifdef ORCHARD_COLD_JOB
    // Construct in wired job storage before programming, without taking
    // an empty ticket. Only ColdJob can bind the producer's later result.
    template<class> friend class ColdJob;
    HostDispatch(HostGrant job,route::Assignment assignment,ColdTicket &ticket,uint64_t &lead,
                 const Allocation &a,IOWorkLoop &loop,IODeviceMemory &bar)
        :job_(job),assignment_(assignment),
         cold_{&ticket,&a.device.pci,&a.device.owner,&loop,&bar,&a.device.epoch,{}},
         post_{},lead_(lead),parent_(a.device.pci),owner_(a.device.owner),power_(ticket.power_),
         issued_(0),last_(0) {}
    bool receive(ColdTicket &ticket) {
        if (used_ || issued_ || post_.domain || cold_.token!=&ticket) return false;
        post_=ticket.take(cold_);
        issued_=last_=nowNs();
        return issued_ && post_.domain;
    }
#endif
    static uint64_t nowNs();
    PowerDrain::Exit finish(bool clean);
    bool fresh();
    bool begin(const HostGrant &,const Allocation &,const Origin &,uint64_t previous);
    bool continuous(const frame::Reading &,const frame::RouteEvidence &) const;
    bool approve(const Placement &) override;
    bool withdraw();
    const HostGrant job_;
    const route::Assignment assignment_;
#ifdef ORCHARD_COLD_COPY
    ColdTicket::Source cold_{};
    bool accessible() const;
    bool held() const;
#endif
#ifdef ORCHARD_COLD_JOB
    frame::AfterInit post_;
#else
    const frame::AfterInit post_;
#endif
    uint64_t &lead_;
    IOPCIDevice &parent_;
    IOService &owner_;
#ifdef ORCHARD_COLD_COPY
    PowerDrain &power_;
#else
    PowerDrain power_;
#endif
#ifdef ORCHARD_COLD_JOB
    uint64_t issued_;
#else
    const uint64_t issued_;
#endif
    uint64_t last_,ordinal_=0;
    bool used_=false,published_=false;
};

enum class Exit { busy, refused, restored, isolated, retired, failed };
struct Result {
    Exit provider;
    Report job;
    PowerDrain::Exit drain=PowerDrain::Exit::complete;
    bool copied() const {
        return provider==Exit::restored && job.complete() && drain==PowerDrain::Exit::complete;
    }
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
    [[nodiscard]] Result runHost(HostDispatch &,uint64_t previous,uint32_t tag);
    // Only the separate power/reset owner may end an isolated job.
    [[nodiscard]] Exit releaseAfterReset();
private:
#ifdef ORCHARD_COLD_JOB
    template<class> friend class ColdJob;
#endif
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
    Result runOnce(Scheduler &,HostDispatch *,uint64_t,uint32_t);
    Result runAdmitted(Scheduler &,HostDispatch *,uint64_t,uint32_t);
    Report review(Scheduler &,uint64_t,uint32_t);
    Exit release(const Report &);
    const Origin origin_;
    Reservation reservation_;
    Session session_;
    unsigned state_=unsigned(State::fresh);
};
}
