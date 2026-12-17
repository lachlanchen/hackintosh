// SPDX-License-Identifier: MIT
#pragma once
#if !defined(ORCHARD_FALCON_BOOT) || defined(ORCHARD_CAPACITY_ONLY) || defined(ORCHARD_ACR_DMA)
#error "Separate ACR controller object only; no qualification or DMA preflight entry"
#endif
#include "AcrSpace.hpp"

namespace orchard::pascal::frame::acr {
enum class Unit : uint8_t { sec2, pmu };
struct Attempt {
    uint64_t generation,ticket,domain,reset,issuedUs;
    uint32_t hwcfg;
};
struct Access {
    Unit unit;
    uint64_t reset,domain;
    firmware::sec2boot::Permit permit;
};
// Relative Falcon offsets, never supplied by an application. The owner
// must separately authorize the exact unit, transport and reset lifetime.
enum class Status : uint32_t {
    irq=0x008, mailbox=0x040, detail=0x044, context=0x048, ack=0x058,
    interface=0x090, request=0x0a4, binding=0x0dc, control=0x100, size=0x108,
    scrub=0x10c, sec2Debug=0x408, index=0x604, pmuDebug=0xc08
};
enum class Command : uint32_t {
    clear=0x004, clearMask=0x014, mailbox=0x040, context=0x048, sec2Instance=0x054,
    ack=0x058, interface=0x090, request=0x0a4, control=0x100, vector=0x104, alias=0x130,
    instructionMode=0x180, instruction=0x184, tag=0x188, dataMode=0x1c0, data=0x1c4,
    pmuInstance=0x480, index=0x604, ucode=0xe00, virt=0xe04, video=0xe08,
    coherent=0xe0c, noncoherent=0xe10
};
class BootPort {
    friend class BootstrapEngine;
    // Pin the already authenticated production inputs and both verified
    // mirrors. The real owner must hold the DMA, WPR, power, reset and IRQ
    // leases and recheck each access under the same exclusion. For unload
    // it must first have independently quiesced all users including SEC2.
    virtual bool claim(Unit,const Attempt &,const Layout &,const firmware::Bootstrap &)=0;
    virtual bool owned(Access,firmware::sec2boot::Stamp &)=0;
    virtual bool read(Access,Status,uint32_t &)=0;
    virtual bool write(Access,Command,uint32_t)=0;
    virtual bool protectedRegion(Access,uint32_t &start,uint32_t &limit)=0;
    virtual bool allowServiceEvents(Access)=0;
protected:
    ~BootPort()=default;
};

// Serialized worker. One state transition per event, no sleep, retry or
// implicit cleanup. After an uncertain write retain the whole reservation.
class BootstrapEngine final {
public:
    enum class State : uint8_t {
        idle, bind, switchContext, codeFirst, codeSecond, descriptor, launch,
        awaitHalt, region, loaded, service, unloaded, refused, isolated
    };
    BootstrapEngine(Space &s,BootPort &port,const firmware::Bootstrap &image)
        : space_(s), port_(port), image_(image) {}
    BootstrapEngine(const BootstrapEngine &)=delete;
    BootstrapEngine &operator=(const BootstrapEngine &)=delete;
    [[nodiscard]] bool load(const Backing &,const Attempt &);
    [[nodiscard]] bool step(const Backing &);
    [[nodiscard]] bool service(const Backing &,firmware::sec2boot::Window,firmware::sec2boot::Queues);
    [[nodiscard]] bool unload(const Backing &,const Attempt &);
    State state() const { return phase_; }
    void cancel();
private:
    template<class> friend class GraphicsWindow;
    template<class> friend class QueueWindow;
    Space &space_;
    BootPort &port_;
    const firmware::Bootstrap &image_;
    State phase_=State::idle;
    Unit unit_=Unit::sec2;
    Attempt attempt_{};
    firmware::sec2boot::BootReport report_{};
    uint32_t start_=0,limit_=0;
    uint64_t now_=0,deadline_=0,launched_=0;
    unsigned steps_=0;
    bool touched_=false,claimed_=false,busy_=false;
    bool begin(const Backing &,const Attempt &,Unit);
    bool fail();
    [[nodiscard]] Access access() const;
    [[nodiscard]] bool current();
    [[nodiscard]] bool read(Status,uint32_t &);
    [[nodiscard]] bool write(Command,uint32_t);
    [[nodiscard]] bool mask(Status,Command,uint32_t bits,uint32_t value);
    [[nodiscard]] bool ready();
    [[nodiscard]] bool bind();
    [[nodiscard]] bool instruction(unsigned block);
    [[nodiscard]] bool descriptor();
    [[nodiscard]] bool halt();
    bool transition();
};
}
