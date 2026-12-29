// SPDX-License-Identifier: MIT
#pragma once
#include "FrameArena.hpp"
#include "Qualification.hpp"
#ifdef ORCHARD_NESTED_POST
#include "Aperture.hpp"
#endif
#if defined(ORCHARD_PMU_POST) || defined(ORCHARD_COPY_CARD)
#include "AfterInit.hpp"
#endif
#ifdef ORCHARD_BOARD_WINDOW
#include "BoardAudit.hpp"
#if defined(ORCHARD_PMU_STATUS) && (!defined(ORCHARD_BOARD_AUDIT) || defined(ORCHARD_BOARD_CAPTURE) || defined(ORCHARD_ROM_PASSES))
#error "Status requires an audited, non-ROM window"
#endif
#ifdef ORCHARD_BOARD_CAPTURE
#ifndef ORCHARD_BOARD_SHAPE
#error "The separate capture target needs the full Surface board survey"
#endif
#include "BoardCapture.hpp"
#endif
#endif
#ifdef ORCHARD_PMU_WINDOW
#if !defined(ORCHARD_BOARD_WINDOW) || !defined(ORCHARD_BOOT_LIMITS)
#error "PMU comparison requires the read-only board layout reader"
#endif
#include "PmuCapacity.hpp"
#endif
#if defined(ORCHARD_COPY_CARD) || defined(ORCHARD_PMU_ROUTES)
#include "CopyStatus.hpp"
#endif
#ifdef ORCHARD_PMU_ROUTES
#if !defined(ORCHARD_PMU_POST) || !defined(ORCHARD_INVENTORY_ONLY) || !defined(ORCHARD_ROUTE_PROBE) || \
    !defined(ORCHARD_ENGINE_PATHS) || defined(ORCHARD_COPY_CARD) || defined(ORCHARD_BOARD_WINDOW)
#error "Route survey requires the separate polling-only post worker"
#endif
#endif
#ifdef ORCHARD_INVENTORY_ONLY
#ifndef ORCHARD_CAPACITY_ONLY
#error "Inventory requires the read-only capacity subset"
#endif
#endif
#if defined(ORCHARD_INVENTORY_ONLY) || defined(ORCHARD_COLD_COPY)
#include "EngineInventory.hpp"
#ifdef ORCHARD_ENGINE_PATHS
#include "EnginePaths.hpp"
#endif
#endif
#ifdef ORCHARD_ROUTE_PROBE
#if defined(ORCHARD_CAPACITY_ONLY) && !defined(ORCHARD_PMU_ROUTES)
#error "Routing is not part of size qualification"
#endif
#include "EngineRoute.hpp"
#endif

class IOPCIDevice;
class IOService;
class IOMapper;
class IODeviceMemory;

namespace orchard::pascal::frame {
// Captured by an exclusive owner after PCI and device-mapper qualification.
// The owner must hold power, mappings and the generation lock until return.
struct Lease {
    uint64_t generation, previous;
    uint32_t base;
    uint16_t command;
    bool valid() const {
        return generation && previous<=~uint64_t(0)-2 && base && !(base&0xffffffu) &&
               (command==2 || command==0x402);
    }
};
struct Reading {
    Sample first, second;
#if defined(ORCHARD_COPY_CARD) || defined(ORCHARD_PMU_ROUTES)
    uint32_t posted=0;
    copy::status::Enables enabled{};
#endif
};

constexpr uint32_t sizeOffset=0x100ce0;
constexpr uint32_t sizePage=sizeOffset&~4095u;
struct View {
    const volatile uint32_t *words;
    uint64_t physical, length;
    bool valid(uint64_t expected) const {
        return words && !(reinterpret_cast<uintptr_t>(words)&4095u) &&
               length==4096 && physical==expected;
    }
};

class Probe final {
    friend class TopologyProbe;
#if defined(ORCHARD_INVENTORY_ONLY) || defined(ORCHARD_COLD_COPY)
    friend class InventoryProbe;
#ifdef ORCHARD_BOARD_WINDOW
    friend class BoardWindow;
#endif
#endif
#ifdef ORCHARD_ROUTE_PROBE
    friend class RouteProbe;
#endif
    bool used=false;
    static uint32_t load(const volatile uint32_t *p) {
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        const uint32_t v=*p;
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        return v;
    }
public:
    Probe()=default;
    Probe(const Probe &)=delete;
    Probe &operator=(const Probe &)=delete;

    // No PCI writes, bus mastering, user offsets, power changes or retries.
    // The adapter releases partial mappings too. Only commit after cleanup.
    template<class Source> bool take(Source &s,Lease lease,Reading &out) {
        if (__atomic_exchange_n(&used,true,__ATOMIC_ACQ_REL) || !lease.valid()) return false;
        auto current=[&]() {
            const auto c=s.state(lease.generation,lease.base);
            return c.card && !c.power && c.command==lease.command;
        };
        if (!current()) return false;
        Reading r{};
        auto read=[&]() {
            const auto id=s.identity();
            if (!id.valid(lease.base) || !current()) return false;
            const auto first=load(id.words);
            if (first!=0x136000a1 || !current()) return false;
#ifdef ORCHARD_COPY_CARD
            using namespace copy::status;
            r.enabled={load(id.words+mcEnable/4),load(id.words+mcPb/4)};
            const auto same=[&] {
                return current() && r.enabled.mc==load(id.words+mcEnable/4) &&
                    r.enabled.pb==load(id.words+mcPb/4) && current();
            };
            if (!r.enabled.valid() || !same()) return false;
            const auto table=s.post();
            if (!table.valid(lease.base+0x22000) || table.words==id.words || !current()) return false;
            const auto marker=table.words+0x40c/4;
            r.posted=load(marker);
            if (r.posted==UINT32_MAX || !(r.posted&2) || !same()) return false;
#endif
            const auto pfb=s.size();
            if (!pfb.valid(lease.base+sizePage) || pfb.words==id.words || !current()) return false;
#ifdef ORCHARD_COPY_CARD
            if (pfb.words==table.words || load(marker)!=r.posted || !same()) return false;
#endif
            const auto size=pfb.words+(sizeOffset-sizePage)/4;
            r.first={lease.generation,lease.previous+1,first,load(size)};
            if (!current()) return false;
            const auto second=load(id.words);
            if (second!=first || !current()) return false;
            r.second={lease.generation,lease.previous+2,second,load(size)};
            if (!current() || load(id.words)!=first || !current()) return false;
#ifdef ORCHARD_COPY_CARD
            if (load(marker)!=r.posted || !same()) return false;
#endif
            Capacity checked{};
            return capacity(r.first,r.second,checked);
        };
        const bool ok=read();
        if (!s.release() || !ok || !current()) return false;
        out=r;
        return true;
    }
};

#ifdef ORCHARD_COPY_CARD
struct RouteEvidence;
#endif
#if defined(ORCHARD_COPY_CARD) || defined(ORCHARD_PMU_POST)
struct SurveyFence {
    explicit SurveyFence(IODeviceMemory &b):bar(b) {}
    IODeviceMemory &bar;
#ifdef ORCHARD_PMU_POST
    virtual uint32_t expectedMarker() const=0;
#ifdef ORCHARD_NESTED_POST
    virtual Config sample(IOPCIDevice &) const=0;
#endif
#endif
#ifdef ORCHARD_COPY_CARD
    virtual bool allowsSlots(const RouteEvidence &) const=0;
#endif
    virtual bool intact() const=0;
    virtual bool separate(const volatile void *,size_t) const=0;
protected:
    ~SurveyFence()=default;
};
#endif

#ifdef ORCHARD_POWER_VISIT
struct VisitBudget;
#endif
// Borrowed, retained by the owner. No public user client, attachment or
// request path. An epoch change invalidates the entire observation.
struct Device {
    IOPCIDevice &pci;
    IOService &owner;
    IOMapper &mapper;
    MapperBinding binding;
    const uint64_t &epoch;
#ifdef ORCHARD_POWER_VISIT
    IODeviceMemory *expectedBar;
    const PowerDrain &drain;
    VisitBudget &budget;
#endif
#if defined(ORCHARD_COPY_CARD) || defined(ORCHARD_PMU_POST)
    const SurveyFence *fence=nullptr;
#endif
};
#if defined(ORCHARD_INVENTORY_ONLY) || defined(ORCHARD_COLD_COPY)
enum class Observation { None, NeedsInit, UnknownTable, Complete };
struct Survey {
    Observation state;
    unsigned present,unshared;
    Reading size;
#ifdef ORCHARD_ENGINE_PATHS
    uint32_t paths=0;
#endif
#ifdef ORCHARD_PMU_POST
    AfterInit post{};
#endif
};

#ifdef ORCHARD_BOARD_WINDOW
// Separate request after qualified inventory. The caller owns
// wired scratch, never the kernel stack or a user-provided range.
enum class BoardStatus { None, Initialized, Shadowed, NoHeader, Unrecognized, Layout };
struct BoardEvidence {
    BoardStatus state;
    uint32_t version, images;
    bool preos;
#ifdef ORCHARD_BOOT_LIMITS
    uint32_t initBlocks=0, combinedBlocks=0;
#ifdef ORCHARD_PMU_WINDOW
    pmu::Evidence power{};
#endif
#endif
};
struct BoardScratch { uint8_t bytes[0x90000]; };
class BoardWindow final {
    bool used=false;
public:
#ifdef ORCHARD_BOARD_CAPTURE
    bool capture=false;
#endif
#ifdef ORCHARD_BOARD_AUDIT
    BoardAudit audit{};
#endif
    BoardWindow()=default;
    BoardWindow(const BoardWindow &)=delete;
    BoardWindow &operator=(const BoardWindow &)=delete;
#ifdef ORCHARD_PMU_STATUS
    bool take(Device,Lease,pmu::Status &);
#else
    bool take(Device,Lease,BoardScratch &,BoardEvidence &);
#endif
};
#endif

// The firmware marker and TOP reside on one page. A stable clear bit
// is useful evidence too: stop there, without even mapping PFB.
class InventoryProbe final {
    bool used=false;
public:
    InventoryProbe()=default;
    InventoryProbe(const InventoryProbe &)=delete;
    InventoryProbe &operator=(const InventoryProbe &)=delete;
    bool take(Device,Lease,Survey &);
};
#endif
#ifndef ORCHARD_INVENTORY_ONLY
bool measure(Probe &,Device,Lease,Reading &);
#endif

#ifdef ORCHARD_ROUTE_PROBE
// Private, inactive build only. Caller pins an independently powered,
// idle PFIFO. The enable bit by itself cannot establish this lease.
struct RouteEvidence {
    route::Snapshot first,second;
    route::Routes routes;
};
class RouteProbe final {
    bool used=false;
#if defined(ORCHARD_COLD_COPY) || defined(ORCHARD_PMU_ROUTES)
    // Retain both sample tables in the wired reservation until unmap.
    RouteEvidence staging{};
#endif
public:
    RouteProbe()=default;
    RouteProbe(const RouteProbe &)=delete;
    RouteProbe &operator=(const RouteProbe &)=delete;
    bool take(Device,Lease,const uint64_t &fifoReady,const Reading &,RouteEvidence &);
};
#endif

// Separate owner evidence: a PCI D0 observation does not establish that
// GR is powered, out of reset or quiesced. No live owner exists yet.
class TopologyProbe final {
    bool used=false;
public:
    TopologyProbe()=default;
    TopologyProbe(const TopologyProbe &)=delete;
    TopologyProbe &operator=(const TopologyProbe &)=delete;

    bool take(Device,Lease,const uint64_t &grReady,const Reading &capacity,gr::Routing &);
};
}
