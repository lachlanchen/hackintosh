// SPDX-License-Identifier: MIT
#pragma once
#ifndef ORCHARD_ROUTE_PROBE
#error "Copy memory requires the isolated engine-route build"
#endif
#include <IOKit/IOTypes.h>
#include "FrameProbe.hpp"
#include "CopyStatus.hpp"
#include "CopyTrial.hpp"

class IOBufferMemoryDescriptor;
class IODMACommand;

namespace orchard::pascal::channel { struct Binding; }

namespace orchard::pascal::copy {
inline bool apart(const volatile void *a,size_t n,const volatile void *b,size_t m) {
    const auto x=reinterpret_cast<uintptr_t>(a),y=reinterpret_cast<uintptr_t>(b);
    return x && y && n && m && x<=~uintptr_t(0)-n && y<=~uintptr_t(0)-m && (x+n<=y || y+m<=x);
}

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

// These three wired pages must be directly reachable: publishing PUT
// cannot synchronize a bounce buffer while the GPU publishes GET beside it.
// The payload and its page tables live in a separate DMA command.
class HostControls final {
    friend class Memory;
    friend class Window;
    HostControls()=default;
    HostControls(const HostControls &)=delete;
    HostControls &operator=(const HostControls &)=delete;
    static constexpr unsigned count=3, bytes=count*page;
    IOReturn prepare(IOMapper &);
    IOReturn discard();
    bool check(IOMapper &,SystemPages,const uint64_t (&)[pages]) const;
    bool direct(IOMapper &,uint64_t (&physical)[count]) const;
    bool translate(IOMapper &,const uint64_t (&)[pages],uint64_t (&)[pages]) const;
    bool separate(const volatile void *p,size_t n) const {
        return !buffer_ || apart(p,n,base_,bytes);
    }
    SystemPages addresses() const { return {bus_[0],bus_[1],bus_[2]}; }
    volatile uint32_t *words(unsigned i) const {
        return active_ && base_ && i<count ? reinterpret_cast<volatile uint32_t *>(base_+i*page) : nullptr;
    }
    IOBufferMemoryDescriptor *buffer_=nullptr;
    IODMACommand *cmd_=nullptr;
    uint8_t *base_=nullptr;
    uint64_t bus_[count]{},physical_[count]{},data_[pages]{};
    bool active_=false;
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
    IOBufferMemoryDescriptor *memory_=nullptr;
    IODMACommand *command_=nullptr;
    Reference *reference_=nullptr;
    const Image *image_=nullptr;
    Placement placement_{};
    HostControls controls_;
    uint64_t io_[pages]{};
    uint32_t tag_=0;
    IOReturn cleanup_=kIOReturnSuccess;
    bool used_=false, prepared_=false, failed_=false, pinned_=false, attempted_=false;
    bool leadHeld_=false;
};
}
