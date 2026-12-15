// SPDX-License-Identifier: MIT
#include "FrameProbe.hpp"
#include "PCIState.hpp"
#include <IOKit/IOMapper.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <mach/task.h>
#ifdef ORCHARD_BOARD_WINDOW
#include "Vbios.hpp"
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

// The caller owns a quiesced, already decoded GP106. No fallback mapper,
// power transition or method to enable decode exists in this adapter.
struct Source {
    Device d;
    IODeviceMemory *bar=nullptr;
    IOMemoryMap *pages[pageCount]{};

    Config state(uint64_t generation,uint32_t base) {
        constexpr Config no{false,0xffff,-1};
        if (__atomic_load_n(&d.epoch,__ATOMIC_ACQUIRE)!=generation || d.owner.isInactive() ||
            d.pci.isInactive() || d.owner.getProvider()!=&d.pci || !d.pci.isOpen(&d.owner) ||
            d.mapper.isInactive() || d.mapper.getPageSize()!=4096 ||
            !d.mapper.metaCast("AppleVTDDeviceMapper")) return no;
        auto parent=d.pci.copyProperty("iommu-parent");
        auto system=__atomic_load_n(&IOMapper::gSystem,__ATOMIC_ACQUIRE);
        const bool ok=d.binding.bound(reinterpret_cast<uintptr_t>(system),
                     reinterpret_cast<uintptr_t>(&d.mapper),
                     reinterpret_cast<uintptr_t>(OSDynamicCast(IOMapper,parent)));
        OSSafeReleaseNULL(parent);
        if (!ok) return no;
        auto c=pciState(&d.pci);
        if (!c.card || c.power || d.pci.configRead32(kIOPCIConfigBaseAddress0)!=base) return no;
        auto current=d.pci.getDeviceMemoryWithRegister(kIOPCIConfigBaseAddress0);
        // The device mapper remains required for DMA. A BAR, however, must
        // match the full CPU physical segment, not a translated device IOVA.
        IOByteCount length=0;
        if (!current || (bar && bar!=current) || current->getLength()!=0x1000000 ||
            current->getPhysicalSegment(0,&length,kIOMemoryMapperNone)!=base ||
            length!=0x1000000) return no;
        bar=current; // borrowed from the open provider
        return __atomic_load_n(&d.epoch,__ATOMIC_ACQUIRE)==generation ? c : no;
    }

    View identity() { return map(pages[0],0); }
#ifdef ORCHARD_BOARD_WINDOW
    View control() { return map(pages[2],0x88000); }
    View board(uint32_t offset) {
        if ((offset & 4095) || offset >= sizeof(BoardScratch)) return {};
        return map(pages[3],0x300000+offset);
    }
    bool unmapBoard() { return drop(pages[3]); }
#endif
#ifdef ORCHARD_INVENTORY_ONLY
    View table() { return map(pages[1],0x22000); }
    View size() { return map(pages[2],sizePage); }
#else
    View size() { return map(pages[1],sizePage); }
#endif
#ifdef ORCHARD_ROUTE_PROBE
    View top() { return map(pages[1],0x22000); }
    View fifo() { return map(pages[2],0x2000); }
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
        constexpr IOOptionBits mode=kIOMapReadOnly|kIOMapInhibitCache;
        m=bar->createMappingInTask(kernel_task,0,kIOMapAnywhere|kIOMapUnique|mode,offset,4096);
        if (!m || m->getAddressTask()!=kernel_task ||
            (m->getMapOptions()&(kIOMapReadOnly|kIOMapCacheMask))!=mode) return {};
        IOByteCount length=0;
        const auto physical=m->getPhysicalSegment(0,&length,kIOMemoryMapperNone);
        if (length!=4096 || m->getLength()!=length) return {};
        return {reinterpret_cast<const volatile uint32_t *>(m->getVirtualAddress()),physical,length};
    }
    static bool drop(IOMemoryMap *&m) {
        if (!m) return true;
        const auto status=m->unmap();
        OSSafeReleaseNULL(m);
        return status==kIOReturnSuccess;
    }
};
}

#ifdef ORCHARD_INVENTORY_ONLY
#include "InventoryProbe.inc"
#ifdef ORCHARD_BOARD_WINDOW
#include "BoardWindow.inc"
#endif
#else
bool measure(Probe &probe,Device device,Lease lease,Reading &out) {
    Source source{device};
    return probe.take(source,lease,out);
}
#endif

#ifdef ORCHARD_ROUTE_PROBE
bool RouteProbe::take(Device device,Lease lease,const uint64_t &fifoReady,
                      const Reading &prior,RouteEvidence &out) {
    Capacity cap{};
    if (__atomic_exchange_n(&used,true,__ATOMIC_ACQ_REL) || !lease.valid() ||
        &fifoReady==&device.epoch || !capacity(prior.first,prior.second,cap) ||
        prior.second.generation!=lease.generation || prior.second.ordinal!=lease.previous)
        return false;
    Source source{device};
    auto ready=[&]() {
        return __atomic_load_n(&fifoReady,__ATOMIC_ACQUIRE)==lease.generation &&
               __atomic_load_n(&device.epoch,__ATOMIC_ACQUIRE)==lease.generation;
    };
    auto current=[&]() {
        if (!ready()) return false;
        const auto c=source.state(lease.generation,lease.base);
        return c.card && !c.power && c.command==lease.command && ready();
    };
    RouteEvidence pair{};
    auto read=[&]() {
        if (!current()) return false;
        const auto id=source.identity();
        if (!id.valid(lease.base) || !current()) return false;
        uint32_t enabled=0;
        const auto live=[&]() {
            if (!ready() || Probe::load(id.words)!=prior.second.boot0 || !ready()) return false;
            const auto word=Probe::load(id.words+0x200/4);
            if (word==UINT32_MAX || !(word&0x100) || (enabled && word!=enabled)) return false;
            enabled=word;
            return ready();
        };
        if (!live() || !current()) return false;
        const auto top=source.top();
        if (!top.valid(lease.base+0x22000) || top.words==id.words || !current() || !live()) return false;
        const auto fifo=source.fifo();
        if (!fifo.valid(lease.base+0x2000) || fifo.words==id.words || fifo.words==top.words ||
            !current() || !live()) return false;

        auto snapshot=[&](route::Snapshot &s,uint64_t ordinal) {
            s.generation=lease.generation;
            s.ordinal=ordinal;
            s.boot=prior.second.boot0;
            s.queueInfo=Probe::load(fifo.words+1);
            const auto count=s.queueInfo&255;
            if (!count || count>route::queues || !ready()) return false;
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
            return current() && live();
        };
        return snapshot(pair.first,lease.previous+1) && snapshot(pair.second,lease.previous+2);
    };
    const bool ok=read();
    if (!source.release() || !ok || !current() ||
        !route::decode(pair.first,pair.second,pair.routes) || !ready()) return false;
    out=pair;
    return true;
}
#endif

#ifndef ORCHARD_CAPACITY_ONLY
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
