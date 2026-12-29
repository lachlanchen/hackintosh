// SPDX-License-Identifier: MIT
#include "FrameProbe.hpp"
#if defined(ORCHARD_PMU_SETTLE) && defined(KERNEL)
#include <IOKit/IOLib.h>
#endif
#ifdef ORCHARD_POWER_VISIT
#include "PowerVisit.hpp"
#endif
#include "PCIState.hpp"
#include <IOKit/IOMapper.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <mach/task.h>
#ifdef ORCHARD_COPY_CARD
#include "FifoRegisters.hpp"
#include <kern/clock.h>
#endif
#ifdef ORCHARD_BOARD_WINDOW
#include "Vbios.hpp"
#ifdef ORCHARD_BOARD_SHAPE
#ifdef KERNEL
#include <libkern/crypto/sha2.h>
#else
#include <CommonCrypto/CommonDigest.h>
#endif
#endif
#ifdef ORCHARD_BOOT_LIMITS
#include "BootLimits.h"
#include "DevinitLayout.hpp"
#endif
#include <kern/clock.h>
#ifndef ORCHARD_INVENTORY_ONLY
#error "Board window requires the bounded inventory probe"
#endif
#endif

namespace orchard::pascal::frame {
namespace {
#ifdef ORCHARD_BOARD_WINDOW
constexpr unsigned pageCount=4;
#elif defined(ORCHARD_INVENTORY_ONLY)
constexpr unsigned pageCount=3;
#elif defined(ORCHARD_CAPACITY_ONLY)
constexpr unsigned pageCount=2;
#else
// Two GP106 clusters. Limit this experiment to the count and three
// partition masks per cluster; no user-specified registers or addresses.
constexpr uint32_t grPages[]={0,0x409000,0x502000,0x500000,0x50a000,0x508000};
constexpr unsigned pageCount=sizeof(grPages)/sizeof(grPages[0]);
#endif

#ifdef ORCHARD_PMU_FENCED
#ifndef ORCHARD_PMU_STATUS
#error "Per-access checks apply only to the separate status-only build"
#endif
#ifdef ORCHARD_POWER_VISIT
using WindowBudget=VisitBudget;
#else
struct WindowBudget {
    BoardAudit *audit;
    uint64_t start=0,prior=0;
    explicit WindowBudget(BoardAudit *log=nullptr) : audit(log) {
        clock_get_uptime(&start);
        prior=start;
    }
    bool operator()() {
        uint64_t now=0,elapsed=0;
        clock_get_uptime(&now);
        if (now<prior) return audit && audit->fail("clock-reversed");
        prior=now;
        absolutetime_to_nanoseconds(now-start,&elapsed);
        if (elapsed>=250000000) return audit && audit->fail("deadline");
        return true;
    }
};
#endif
#endif

// The caller owns a quiesced, already decoded GP106. No fallback mapper,
// power transition or method to enable decode exists in this adapter.
struct Source {
    Device d;
    IODeviceMemory *bar=nullptr;
    IOMemoryMap *pages[pageCount]{};

#ifdef ORCHARD_NESTED_POST
    Config pollingState() const {
        return d.fence ? d.fence->sample(d.pci) : Config{false,0xffff,-1};
    }
#endif
#ifdef ORCHARD_PMU_FENCED
    Config state(uint64_t generation,uint32_t base,uint16_t command,WindowBudget &timeLeft) {
        auto permit=[&]() {
#ifdef ORCHARD_POWER_VISIT
            if (!d.drain.running()) return false;
#endif
            return timeLeft() && __atomic_load_n(&d.epoch,__ATOMIC_ACQUIRE)==generation &&
                !d.owner.isInactive() && !d.pci.isInactive() && d.owner.getProvider()==&d.pci &&
                d.pci.isOpen(&d.owner) && !d.mapper.isInactive() &&
                __atomic_load_n(&d.epoch,__ATOMIC_ACQUIRE)==generation;
        };
        if (!permit()) return {false,0xffff,-1};
#else
    Config state(uint64_t generation,uint32_t base) {
#endif
#include "BarState.inc"
    }

    View identity() { return map(pages[0],0); }
#ifdef ORCHARD_BOARD_WINDOW
    View control() { return map(pages[2],0x88000); }
#ifndef ORCHARD_PMU_STATUS
    View board(uint32_t offset) {
        if ((offset & 4095) || offset >= sizeof(BoardScratch)) return {};
        return map(pages[3],0x300000+offset);
    }
    bool unmapBoard() { return drop(pages[3]); }
#endif
#ifdef ORCHARD_PMU_WINDOW
    View power() { return map(pages[3],pmu::page); }
#endif
#endif
#if defined(ORCHARD_INVENTORY_ONLY) || defined(ORCHARD_COLD_COPY)
    View table() { return map(pages[1],0x22000); }
#endif
#ifdef ORCHARD_COLD_COPY
    View inventorySize() { return map(pages[2],sizePage); }
#endif
#ifdef ORCHARD_INVENTORY_ONLY
    View size() { return map(pages[2],sizePage); }
#else
    View size() { return map(pages[1],sizePage); }
#endif
#ifdef ORCHARD_ROUTE_PROBE
    View top() { return map(pages[1],0x22000); }
    View fifo() { return map(pages[2],0x2000); }
#ifdef ORCHARD_COPY_CARD
    View post() { return map(pages[2],0x22000); }
    View slots(unsigned first) {
        static_assert(pageCount>=4);
        return first<channel::fifo::channels && !(first%channel::fifo::perPage) ?
            map(pages[3],channel::fifo::slotPage(first)) : View{};
    }
    bool unmapSlots() { return drop(pages[3]); }
#endif
#endif
#ifndef ORCHARD_CAPACITY_ONLY
    View engine(unsigned i) { return i<pageCount ? map(pages[i],grPages[i]) : View{}; }
#endif
    bool release() {
        bool ok=true;
        for (unsigned i=pageCount; i; --i)
            if (!drop(pages[i-1])) ok=false;
        return ok;
    }
private:
    View map(IOMemoryMap *&m,uint32_t offset) {
        if (!bar || m) return {};
#ifdef ORCHARD_PMU_POST
        if (!d.fence || !d.fence->intact()) return {};
#endif
        constexpr IOOptionBits mode=kIOMapReadOnly|kIOMapInhibitCache;
        m=bar->createMappingInTask(kernel_task,0,kIOMapAnywhere|kIOMapUnique|mode,offset,4096);
        if (!m || m->getAddressTask()!=kernel_task ||
            (m->getMapOptions()&(kIOMapReadOnly|kIOMapCacheMask))!=mode) return {};
        IOByteCount length=0;
        const auto physical=m->getPhysicalSegment(0,&length,kIOMemoryMapperNone);
        if (length!=4096 || m->getLength()!=length) return {};
        auto words=reinterpret_cast<const volatile uint32_t *>(m->getVirtualAddress());
#if defined(ORCHARD_COPY_CARD) || defined(ORCHARD_PMU_POST)
        if (d.fence && (!d.fence->separate(words,length) || !d.fence->intact())) return {};
#endif
        return {words,physical,length};
    }
    static bool drop(IOMemoryMap *&m) {
        if (!m) return true;
        const auto status=m->unmap();
        OSSafeReleaseNULL(m);
        return status==kIOReturnSuccess;
    }
};

#ifdef ORCHARD_COPY_CARD
// A nonempty channel anywhere vetoes our private FIFO experiment. Empty
// samples cannot grant ownership; the board owner must also exclude writers.
template<class Match,class Check>
bool vacant(Source &source,uint32_t base,View id,View top,View fifo,
            const route::Snapshot &s,Match match,Check posted) {
    namespace reg=channel::fifo;
    namespace st=copy::status;
    if (!s.channels || s.channels>reg::channels || (s.channels&(s.channels-1)) ||
        (s.queueInfo&255)>st::queues) return false;
    uint64_t start=0;
    clock_get_uptime(&start);
    auto last=start;
    auto current=[&]() {
        uint64_t now=0,elapsed=0;
        clock_get_uptime(&now);
        if (now<last) return false;
        last=now;
        absolutetime_to_nanoseconds(now-start,&elapsed);
        return elapsed<100000000 && posted();
    };
    auto reset=[&](unsigned offset) {
        return offset>=reg::global && offset<reg::global+4096 &&
               match(fifo.words+(offset-reg::global)/4,0);
    };
    auto quiet=[&]() {
        if (!current() || !match(fifo.words+1,s.queueInfo) || !match(fifo.words+2,s.channels) ||
            !reset(st::fifoInterrupt) || !reset(st::mmuFault) || !reset(st::dmaInterrupt) ||
            !reset(reg::preempt)) return false;
        // Channel pages may take multiple mappings. A stable queue count
        // alone does not exclude a change of engine or runlist ownership.
        for (unsigned i=0;i<route::entries;++i)
            if (!match(top.words+0x700/4+i,s.device[i])) return false;
        for (unsigned i=0;i<(s.queueInfo&255);++i)
            if (!match(fifo.words+0x390/4+i,s.runMask[i])) return false;
        for (unsigned i=0;i<reg::lists;++i) if (!reset(reg::status(i))) return false;
        for (unsigned i=0;i<st::engines;++i) if (!reset(st::engine(i))) return false;
        return current();
    };
    if (!quiet()) return false;
    for (unsigned pass=0;pass<2;++pass) {
        for (unsigned first=0;first<s.channels;first+=reg::perPage) {
            const auto page=source.slots(first);
            if (!page.valid(base+reg::slotPage(first)) || page.words==id.words ||
                page.words==top.words || page.words==fifo.words || !quiet()) return false;
            for (unsigned i=0;i<reg::perPage && first+i<s.channels;++i) {
                if (!match(page.words+2*i,0) || !match(page.words+2*i+1,0)) return false;
                if (i%64==63 && !current()) return false;
            }
            if (!source.unmapSlots() || !quiet()) return false;
        }
    }
    return true;
}
#endif
}

#if defined(ORCHARD_INVENTORY_ONLY) || defined(ORCHARD_COLD_COPY)
#ifndef ORCHARD_POWER_VISIT
#include "InventoryProbe.inc"
#endif
#ifdef ORCHARD_BOARD_WINDOW
#ifdef ORCHARD_PMU_STATUS
#include "PowerWindow.inc"
#else
#include "BoardWindow.inc"
#endif
#endif
#endif
#ifndef ORCHARD_INVENTORY_ONLY
bool measure(Probe &probe,Device device,Lease lease,Reading &out) {
#ifdef ORCHARD_COLD_COPY
    if (lease.command!=2 || !device.fence || device.fence->expectedMarker()) return false;
#endif
    Source source{device};
    return probe.take(source,lease,out);
}
#endif

#ifdef ORCHARD_ROUTE_PROBE
bool RouteProbe::take(Device device,Lease lease,const uint64_t &fifoReady,
                      const Reading &prior,RouteEvidence &out) {
    Capacity cap{};
    if (__atomic_exchange_n(&used,true,__ATOMIC_ACQ_REL) || !lease.valid() ||
#ifdef ORCHARD_COLD_COPY
        lease.command!=2 || !device.fence || device.fence->expectedMarker() ||
#elif defined(ORCHARD_PMU_ROUTES)
        lease.command!=0x402 || !device.fence || !prior.enabled.valid() ||
        !(prior.posted&2) || device.fence->expectedMarker()!=prior.posted ||
#endif
        &fifoReady==&device.epoch || !capacity(prior.first,prior.second,cap) ||
        prior.second.generation!=lease.generation || prior.second.ordinal!=lease.previous)
        return false;
    Source source{device};
    auto ready=[&]() {
#if defined(ORCHARD_COPY_CARD) || defined(ORCHARD_PMU_ROUTES)
        if (device.fence && !device.fence->intact()) return false;
#endif
        return __atomic_load_n(&fifoReady,__ATOMIC_ACQUIRE)==lease.generation &&
               __atomic_load_n(&device.epoch,__ATOMIC_ACQUIRE)==lease.generation;
    };
    auto current=[&]() {
        if (!ready()) return false;
        const auto c=source.state(lease.generation,lease.base);
        return c.card && !c.power && c.command==lease.command && ready();
    };
#if defined(ORCHARD_COLD_COPY) || defined(ORCHARD_PMU_ROUTES)
    auto &pair=staging;
#else
    RouteEvidence pair{};
#endif
    auto read=[&]() {
        if (!current()) return false;
        const auto id=source.identity();
        if (!id.valid(lease.base) || !current()) return false;
        uint32_t enabled=0;
        const auto live=[&]() {
            if (!ready() || Probe::load(id.words)!=prior.second.boot0 || !ready()) return false;
            const auto word=Probe::load(id.words+0x200/4);
            if (word==UINT32_MAX || !(word&0x100) || (enabled && word!=enabled)) return false;
#if defined(ORCHARD_COPY_CARD) || defined(ORCHARD_PMU_ROUTES)
            if (device.fence && (!prior.enabled.valid() || word!=prior.enabled.mc || !ready() ||
                Probe::load(id.words+copy::status::mcPb/4)!=prior.enabled.pb)) return false;
#endif
#ifdef ORCHARD_PMU_ROUTES
            // The prior survey ran with interrupt delivery disabled.
            // Reject a new pending event or route without clearing it.
            constexpr unsigned interrupts[]={0x100,0x104,0x140,0x144};
            for (const unsigned reg : interrupts)
                if (!ready() || Probe::load(id.words+reg/4)) return false;
#endif
            enabled=word;
            return ready();
        };
        if (!live() || !current()) return false;
        const auto top=source.top();
        if (!top.valid(lease.base+0x22000) || top.words==id.words || !current() || !live()) return false;
#if defined(ORCHARD_COPY_CARD) || defined(ORCHARD_PMU_ROUTES)
        auto posted=[&]() {
            return !device.fence || ((prior.posted&2) && prior.posted!=UINT32_MAX &&
                   ready() && Probe::load(top.words+0x40c/4)==prior.posted && current() && live());
        };
        if (!posted()) return false;
#endif
        const auto fifo=source.fifo();
        if (!fifo.valid(lease.base+0x2000) || fifo.words==id.words || fifo.words==top.words ||
            !current() || !live()) return false;

        auto snapshot=[&](route::Snapshot &s,uint64_t ordinal) {
#if defined(ORCHARD_COPY_CARD) || defined(ORCHARD_PMU_ROUTES)
            if (!posted()) return false;
#endif
            s.generation=lease.generation;
            s.ordinal=ordinal;
            s.boot=prior.second.boot0;
            s.queueInfo=Probe::load(fifo.words+1);
            const auto count=s.queueInfo&255;
            if (!count || count>route::queues || !ready()) return false;
#ifdef ORCHARD_PMU_ROUTES
            if (count>copy::status::queues || prior.enabled.pb>>count) return false;
#endif
            s.channels=Probe::load(fifo.words+2);
            if (!s.channels || s.channels>4096 || !current() || !live()) return false;
            for (unsigned i=0;i<route::entries;++i) {
                if (!ready()) return false;
                s.device[i]=Probe::load(top.words+0x700/4+i);
                if (i%8==7 && (!current() || !live())) return false;
            }
            for (unsigned i=0;i<count;++i) {
                if (!ready()) return false;
                s.runMask[i]=Probe::load(fifo.words+0x390/4+i);
                if (i%8==7 && (!current() || !live())) return false;
            }
#if defined(ORCHARD_COPY_CARD) || defined(ORCHARD_PMU_ROUTES)
            if (!posted()) return false;
#endif
            return current() && live();
        };
        if (!snapshot(pair.first,lease.previous+1) || !snapshot(pair.second,lease.previous+2) ||
            !route::decode(pair.first,pair.second,pair.routes)) return false;
#ifdef ORCHARD_COPY_CARD
        if (device.fence) {
            if (!ready() || !device.fence->allowsSlots(pair) || !ready()) return false;
            const auto match=[&](const volatile uint32_t *word,uint32_t expected) {
                return ready() && Probe::load(word)==expected && ready();
            };
            return vacant(source,lease.base,id,top,fifo,pair.second,match,posted);
        }
#endif
        return true;
    };
    const bool ok=read();
    if (!source.release() || !ok || !current() || !ready()) return false;
    out=pair;
    return true;
}
#endif

#if !defined(ORCHARD_CAPACITY_ONLY) && !defined(ORCHARD_COPY_CARD)
bool TopologyProbe::take(Device device,Lease lease,const uint64_t &grReady,
                         const Reading &prior,gr::Routing &out) {
    Capacity cap{};
    if (__atomic_exchange_n(&used,true,__ATOMIC_ACQ_REL) || !lease.valid() ||
        &grReady==&device.epoch || !capacity(prior.first,prior.second,cap) ||
        prior.second.generation!=lease.generation || prior.second.ordinal!=lease.previous)
        return false;
    Source source{device};
    auto ready=[&]() { return __atomic_load_n(&grReady,__ATOMIC_ACQUIRE)==lease.generation; };
    auto current=[&]() {
        if (!ready()) return false;
        const auto c=source.state(lease.generation,lease.base);
        return c.card && !c.power && c.command==lease.command && ready();
    };
    if (!current()) return false;
    View pages[pageCount]{};
    auto open=[&](unsigned index) {
        auto &view=pages[index];
        if (!view.words) {
            view=source.engine(index);
            if (!view.valid(lease.base+grPages[index])) return false;
            for (unsigned i=0;i<index;++i)
                if (view.words==pages[i].words) return false;
        }
        return current();
    };
    auto identity=[&]() {
        return open(0) && Probe::load(pages[0].words)==prior.second.boot0 && current();
    };
    auto sample=[&](gr::Sample &s,uint64_t ordinal) {
        s.generation=lease.generation;
        s.ordinal=ordinal;
        s.boot0=prior.second.boot0;
        auto read=[&](unsigned index,unsigned offset) {
            const auto value=Probe::load(pages[index].words+offset/4);
            s.fields[s.count++]={grPages[index]+offset,value};
            return value;
        };
        if (!open(1) || (read(1,0x604)&31)!=2 || !current()) return false;
        static_assert(gr::ppcs==3 && gr::maxGPC>=2 && gr::maxTPC==5);
        for (unsigned g=0;g<2;++g) {
            const unsigned cluster=2+2*g;
            if (!open(cluster) || read(cluster,0x608)!=5 || !current()) return false;
            if (!open(cluster+1)) return false;
            for (unsigned p=0;p<gr::ppcs;++p)
                if (read(cluster+1,0xc30+4*p)>31 || !current()) return false;
        }
        return true;
    };
    gr::Sample first{},second{};
    const bool ok=identity() && sample(first,lease.previous+1) && identity() &&
                  sample(second,lease.previous+2) && identity();
    if (!source.release() || !ok || !current() || !gr::distribution(first,second,out.image))
        return false;
    out.first=first;
    out.second=second;
    return true;
}
#endif
}
