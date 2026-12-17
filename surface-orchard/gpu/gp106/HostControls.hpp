// SPDX-License-Identifier: MIT
#pragma once
#if !defined(ORCHARD_ROUTE_PROBE) && !defined(ORCHARD_HOST_SURVEY)
#error "Private to the copy experiment and the non-submitting mapper check"
#endif
#include <IOKit/IOTypes.h>
#include "CopyTrial.hpp"
#ifdef ORCHARD_COLD_JOB
#include "ColdRanges.hpp"
#endif

class IOBufferMemoryDescriptor;
class IODMACommand;
class IOMapper;

namespace orchard::pascal::copy {
inline bool apart(const volatile void *a,size_t n,const volatile void *b,size_t m) {
    const auto x=reinterpret_cast<uintptr_t>(a),y=reinterpret_cast<uintptr_t>(b);
    return x && y && n && m && x<=~uintptr_t(0)-n && y<=~uintptr_t(0)-m && (x+n<=y || y+m<=x);
}

// These three wired pages must be directly reachable: publishing PUT
// cannot synchronize a bounce buffer while the GPU publishes GET beside it.
// The payload and its page tables live in a separate DMA command.
class HostControls final {
    friend class Memory;
    friend class HostSurvey;
    friend class Payload;
    friend class Window;
#ifdef ORCHARD_COLD_JOB
    const ColdRanges *ranges_=nullptr;
#endif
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

// The survey and the CE experiment use exactly the same data allocation,
// but only the latter can install a channel. Its owner may need to keep
// the backing pinned past destruction, so teardown is always explicit.
class Payload final {
    friend class Memory;
    friend class HostSurvey;
    Payload()=default;
    Payload(const Payload &)=delete;
    Payload &operator=(const Payload &)=delete;
    IOReturn reserve(IOMapper &,const HostControls &,bool system);
    IOReturn map(IOMapper &,HostControls &);
    IOReturn discard();
    IOBufferMemoryDescriptor *descriptor=nullptr;
#ifdef ORCHARD_COLD_JOB
    void *address_=nullptr;
    void *currentAddress() const;
#endif
    IODMACommand *command=nullptr;
    uint64_t io[pages]{};
    bool prepared=false;
};
}
