// SPDX-License-Identifier: MIT
#pragma once
#ifndef ORCHARD_ROUTE_PROBE
#error "Copy memory requires the isolated engine-route build"
#endif
#include <IOKit/IOTypes.h>
#include "FrameProbe.hpp"
#include "CopyStatus.hpp"
#include "HostControls.hpp"

namespace orchard::pascal::channel { struct Binding; }

namespace orchard::pascal::copy {
// The private owner must keep all three independent leases and the mapper
// pinned through cleanup. No value in this API comes from a user request.
struct Hold {
    IOMapper &mapper;
    const uint64_t &epoch, &fifoReady, &ticket;
};
struct Placement {
    uint64_t generation, ticket, ordinal, runlist;
    channel::Slots slots;
    route::Lane lane;
    status::Enables enabled;
    uint32_t engineMask;
    SystemPages system{};
};

// One region exclusively pinned for this ticket, with all unavailable
// subranges in increasing order. This is not a map of all installed VRAM.
struct Pool {
    static constexpr uint64_t unit=65536;
    static constexpr unsigned maximum=16;
    uint64_t generation, ticket;
    gr::Reservation extent;
    unsigned count;
    gr::Reservation held[maximum];
};
struct Selection { unsigned channel, group, runQueue; };
bool allocate(const frame::Reading &,const frame::RouteEvidence &,const Pool &,
              Selection,unsigned instance,frame::Grant &);
bool place(const frame::Reading &,const frame::RouteEvidence &,frame::Grant,
           unsigned instance,Placement &);
bool placeSystem(const frame::Reading &,const frame::RouteEvidence &,uint64_t ticket,
                 unsigned instance,const route::Assignment *expected,Placement &);

// One transfer, one owner, sleepable context. No MMIO or submission.
// Destruction must never unmap a possibly active or isolated channel.
class Memory final {
public:
    Memory()=default;
    ~Memory();
    Memory(const Memory &)=delete;
    Memory &operator=(const Memory &)=delete;
    IOReturn prepare(Hold,const frame::Reading &,const frame::RouteEvidence &,
                     frame::Grant,unsigned instance,uint32_t tag,IOReturn &cleanup);
    IOReturn prepareSystem(Hold,const frame::Reading &,const frame::RouteEvidence &,
                           uint64_t ticket,unsigned instance,uint32_t tag,IOReturn &cleanup);
    IOReturn verifyInitial(Hold);
    IOReturn discard();
private:
    friend class Queue;
    friend class Window;
    friend class Session;
    friend class Provider;
#ifdef ORCHARD_COLD_JOB
    template<class> friend class ColdJob;
    bool protect(const ColdRanges &ranges) {
        if (used_ || controls_.ranges_ || !ranges.full()) return false;
        controls_.ranges_=&ranges;
        return true;
    }
    void unprotect() { controls_.ranges_=nullptr; }
#endif
    struct Reference;
    channel::Binding binding() const;
    bool current(Hold) const;
    bool directControls(Hold) const;
    volatile uint32_t *hostUserd() const { return controls_.words(1); }
    bool separate(const volatile void *,size_t) const;
    IOReturn allocateData(Hold,uint32_t tag,IOReturn &cleanup);
    IOReturn verify(Hold,State);
    IOReturn fault(IOReturn rc) { failed_=true; return rc; }
    IOMapper *mapper_=nullptr;
    const uint64_t *epoch_=nullptr,*ready_=nullptr,*ticket_=nullptr;
    Payload payload_;
    Reference *reference_=nullptr;
    const Image *image_=nullptr;
    Placement placement_{};
    HostControls controls_;
    uint32_t tag_=0;
    IOReturn cleanup_=kIOReturnSuccess;
    bool prepared() const { return payload_.prepared; }
    bool used_=false, failed_=false, pinned_=false, attempted_=false;
    bool leadHeld_=false;
};
}
