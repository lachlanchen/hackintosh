// SPDX-License-Identifier: MIT
#pragma once
#if !defined(ORCHARD_ACR_DMA) || defined(ORCHARD_CAPACITY_ONLY) || defined(ORCHARD_COPY_CARD)
#error "Unpublished ACR DMA preparation only"
#endif
#include "AcrSpace.hpp"
#include "FrameProbe.hpp"
#include "QueueBacking.hpp"
#include "../../fusion/DomainLease.hpp"
#include <IOKit/IOTypes.h>

class IOBufferMemoryDescriptor;
class IODMACommand;

namespace orchard::pascal::frame::acr {
// Private to one already-open device work loop. The owner supplies the
// training tag and holds power, the grant, immutable hash-qualified
// firmware inputs, and the device objects until discard() returns.
struct Reservation {
    Lease board;
    uint64_t ticket, domain;
    uint32_t tag;
};
struct Staging {
    Layout layout;
    Mirror mirror;
    firmware::Bootstrap bootstrap;
};

// No public requests, firmware delivery, BAR mapping or bus mastering.
// Never publish these tables: release is only valid before first use by
// a controller. A live owner would also need a confirmed unload path.
class Memory final {
public:
    Memory(Device dev,firmware::sec2boot::QueuePort &port) : device_(dev), space_(port) {}
    Memory(const Memory &)=delete;
    Memory &operator=(const Memory &)=delete;
    ~Memory();
    [[nodiscard]] IOReturn prepare(const Reservation &,Reading,Grant,const firmware::Components &);
    [[nodiscard]] const Staging *check(const Reservation &);
    [[nodiscard]] IOReturn discard();
private:
    static constexpr unsigned count=6, total=count+vm::pages+1;
    static constexpr unsigned extent=count*page;
    struct Translation {
        uint64_t device[total],physical[total];
    };
    Device device_;
    Space space_;
    DomainLease<IOMapper> mapper_;
    IODeviceMemory *bar_=nullptr;
    Reservation held_{};
    channel::QueueBacking queue_;
    channel::Mappings maps_{};
    Translation initial_{};
    Backing pins_{};
    IOBufferMemoryDescriptor *buffer_=nullptr;
    IODMACommand *cmd_=nullptr;
    uint8_t *base_=nullptr;
    Staging *stage_=nullptr;
    bool taken_=false,active_=false,ready_=false;
    IOReturn cleanup_=kIOReturnSuccess;
    Config state();
    bool current();
    bool same(const Reservation &) const;
    bool translate(Translation &);
    bool stable();
    IOReturn verify();
};
}
