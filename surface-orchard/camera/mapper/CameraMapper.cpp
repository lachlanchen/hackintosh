// SPDX-License-Identifier: GPL-2.0-only
#include "CameraMapper.hpp"
#include "CameraRing.hpp"
#include <IOKit/IOLib.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IODMACommand.h>
#include <IOKit/IOMapper.h>
#include <IOKit/pci/IOPCIDevice.h>
#include <mach/task.h>

namespace orchard::cio2 {
namespace {
uintptr_t systemDomain() {
    return reinterpret_cast<uintptr_t>(__atomic_load_n(&IOMapper::gSystem,__ATOMIC_ACQUIRE));
}

struct Binding {
    IOPCIDevice &pci;
    IOService &owner;
    IOMapper &mapper;
    const uint64_t &generation;
    uint64_t epoch,deviceID,mapperID;
    uintptr_t system;
    uint16_t command;
#ifdef ORCHARD_STATION_VIDEO
    const fusion::StationVideo *station=nullptr;
#endif
    bool valid(bool active=false) const {
#ifdef ORCHARD_STATION_VIDEO
        if (station && !station->separate(mapper)) return false;
#endif
        // Both entry points retain the mapper until the last binding check.
#ifdef ORCHARD_DOMAIN_LEASE
        if (!mapper.metaCast("AppleVTDDeviceMapper")) return false;
#endif
        if (!epoch || !deviceID ||
#ifndef ORCHARD_DOMAIN_LEASE
            !mapperID ||
#endif
            deviceID==mapperID || !system || (system&7) ||
            system==reinterpret_cast<uintptr_t>(&mapper) || system!=systemDomain() ||
            __atomic_load_n(&generation,__ATOMIC_ACQUIRE)!=epoch ||
            pci.isInactive() || owner.isInactive() || owner.getProvider()!=&pci || !pci.isOpen(&owner) ||
            owner.getProperty("IOPCIUseDeviceMapper")!=kOSBooleanTrue ||
            pci.getRegistryEntryID()!=deviceID || mapper.getRegistryEntryID()!=mapperID ||
            mapper.isInactive() || mapper.getPageSize()!=4096 ||
            pci.getBusNumber()!=0 || pci.getDeviceNumber()!=20 || pci.getFunctionNumber()!=3 ||
            (command&~0x402u) || pci.configRead16(kIOPCIConfigCommand)!=(command|(active?4u:0u)) ||
            pci.configRead32(kIOPCIConfigVendorID)!=0x9d328086 ||
            pci.configRead32(kIOPCIConfigSubSystemVendorID)!=0x72708086 ||
            pci.configRead32(kIOPCIConfigRevisionID)!=0x04800001) return false;
        UInt8 pm=0;
        if (!pci.findPCICapability(kIOPCIPowerManagementCapability,&pm) ||
            pm<0x40 || pm>0xf8 || (pm&3) || pci.configRead8(pm)!=kIOPCIPowerManagementCapability ||
            (pci.configRead16(pm+4)&3)) return false;
        OSObject *parent=pci.copyProperty("iommu-parent");
        const bool same=parent==&mapper;
        OSSafeReleaseNULL(parent);
        return same && pci.isOpen(&owner) && !pci.isInactive() && !owner.isInactive() &&
            owner.getProvider()==&pci && !mapper.isInactive() && system==systemDomain() &&
            __atomic_load_n(&generation,__ATOMIC_ACQUIRE)==epoch;
    }
};

struct Map {
    oc_dma *slot;
    IOBufferMemoryDescriptor *memory;
    IODMACommand *dma;
    uint8_t *base;
    uint64_t *list;
    unsigned bytes,pages;
    bool prepared;
#ifdef ORCHARD_MAPPED_VIDEO
    bool initialized;
#endif

    bool bound() const {
        return prepared && dma->getMemoryDescriptor()==memory &&
            memory->getBytesNoCopy()==base && memory->getLength()==pages*4096u;
    }
    bool segments(bool compare) const {
        if (!bound()) return false;
        UInt64 offset=0;
        for (unsigned i=0;i<pages;++i) {
            UInt32 count=1;
            IODMACommand::Segment64 s{};
            if (dma->gen64IOVMSegments(&offset,&s,&count)!=kIOReturnSuccess ||
                count!=1 || s.fLength!=4096 || !s.fIOVMAddr || (s.fIOVMAddr&4095) ||
                s.fIOVMAddr>=(1ull<<39) || offset!=(i+1)*4096u) return false;
            if (compare && list[i]!=s.fIOVMAddr) return false;
            if (!compare) list[i]=s.fIOVMAddr;
        }
        return bound();
    }
    bool make(IOMapper &mapper) {
        const unsigned length=pages*4096;
        memory=IOBufferMemoryDescriptor::inTaskWithOptions(kernel_task,kIODirectionInOut,length,4096);
        if (!memory || memory->getLength()!=length) return false;
        base=static_cast<uint8_t *>(memory->getBytesNoCopy());
        if (!base || (uintptr_t(base)&4095) || uintptr_t(base)>UINTPTR_MAX-(length-1)) return false;
        dma=IODMACommand::withSpecification(kIODMACommandOutputHost64,39,4096,
                                             IODMACommand::kMapped,length,4096,&mapper);
        prepared=dma && dma->setMemoryDescriptor(memory,true)==kIOReturnSuccess;
        if (!segments(false)) return false;
        *slot={0,bytes,base,list,pages,true,memory,dma};
        return true;
    }
    bool matches(const oc_dma &b,unsigned n) const {
        return slot==&b && !b.id && b.valid && b.bytes==n && bytes==n && b.pages==pages &&
               b.va==base && b.pa==list && b.memory==memory && b.command==dma;
    }
    bool release() {
        bool ok=true;
        if (dma) {
            if (prepared && dma->complete()!=kIOReturnSuccess) ok=false;
            if (dma->getMemoryDescriptor() && dma->clearMemoryDescriptor(false)!=kIOReturnSuccess)
                ok=false;
            OSSafeReleaseNULL(dma);
        }
#ifdef ORCHARD_MAPPED_VIDEO
        if (initialized) bzero(base,pages*4096);
#endif
        OSSafeReleaseNULL(memory);
        *slot={};
        *this={};
        return ok;
    }
};

// Keep authoritative ownership separate from every software descriptor.
// The callbacks belong only to the private copy of the layout producer.
struct Session {
    static void *operator new(size_t n) noexcept { return IOMalloc(n); }
    static void operator delete(void *p) noexcept { IOFree(p,sizeof(Session)); }

    const Binding binding;
    oc_dev dev{};
    oc_cio2 ring{};
    Map maps[maxMaps]{};
    uint64_t address[maxPages]{};
    uint32_t scratch[maxPages];
    unsigned used=0, pages=0;
    bool released=true;

    explicit Session(const Binding &b):binding(b) {
        dev.pci=this;
#ifdef ORCHARD_MAPPED_VIDEO
        dev.mapping=this;
#endif
    }
#ifdef ORCHARD_MAPPED_VIDEO
    oc_cio2 *capture=nullptr;
    bool attempted=false;
#endif

    int allocate(oc_dma *slot,size_t bytes) {
        if (!slot || !bytes || bytes>2097152 || used>=maxMaps || dev.master || dev.quarantine ||
            !binding.valid()) return -1;
        const unsigned n=unsigned((bytes+4095)/4096);
        if (n>maxPages-pages) return -1;
        for (unsigned i=0;i<used;++i) if (maps[i].slot==slot) return -1;
        Map &entry=maps[used++];
        entry.slot=slot;
        entry.bytes=unsigned(bytes);
        entry.pages=n;
        entry.list=address+pages;
        pages+=n;
        if (!entry.make(binding.mapper) || !binding.valid()) return -1;
        for (unsigned i=0;i+1<used;++i) {
            const auto &other=maps[i];
            const uintptr_t a=uintptr_t(other.base), b=uintptr_t(entry.base);
            if (other.memory==entry.memory || other.dma==entry.dma ||
                (a<b ? b-a<other.pages*4096 : a-b<n*4096)) return -1;
        }
        bzero(entry.base,n*4096);
#ifdef ORCHARD_MAPPED_VIDEO
        entry.initialized=true;
#endif
        return 0;
    }

    int drop(oc_dma *slot) {
        for (unsigned i=0;i<used;++i) {
            Map &entry=maps[i];
            if (entry.slot==slot) {
                if (!entry.release()) released=false;
                break;
            }
        }
        return released ? 0 : -1;
    }

    bool storage(const Mode &m,const oc_cio2 &layout) {
        unsigned index=0;
        const auto accept=[&](const oc_dma &d,unsigned size) {
            return index<used && maps[index++].matches(d,size);
        };
        if (!accept(layout.fbpt,4096) || !accept(layout.dummy_page,4096) ||
            !accept(layout.dummy_lop,4096)) return false;
        const unsigned bytes=m.stride*m.height;
        const bool full=bytes>2097152;
        for (unsigned i=0;i<m.slots;++i) {
            if (!accept(layout.buf[i],full ? unsigned(OCPartBytes) : bytes)) return false;
            if (full) for (const auto &tail:layout.tail[i]) if (!accept(tail,OCPartBytes)) return false;
            if (!accept(layout.lop[i][0],4096) || (full && !accept(layout.lop[i][1],4096))) return false;
        }
        if (index!=used || pages!=3+m.slots*((bytes+4095)/4096+(full ? 2 : 1))) return false;
        for (unsigned i=0;i<pages;++i) scratch[i]=uint32_t(address[i]>>12);
        return distinct(scratch,pages);
    }

    Result exercise(const Mode &m) {
        if (!binding.valid()) return Result::binding;
        if (oc_cio2_setup(&ring,&dev,m.port,m.lanes,m.hz,m.width,m.height,m.slots))
            return Result::allocation;
        if (ring.dev!=&dev || dev.master || dev.quarantine || !storage(m,ring)) return Result::layout;
        const unsigned directions[]={kIODirectionOut,kIODirectionIn};
        for (unsigned direction:directions) {
            if (!binding.valid()) return Result::binding;
            for (unsigned i=0;i<used;++i) {
                Map &entry=maps[i];
                if (!binding.valid()) return Result::binding;
                if (!entry.bound() || entry.dma->synchronize(direction)!=kIOReturnSuccess)
                    return Result::sync;
                if (!binding.valid()) return Result::binding;
                if (!entry.segments(true)) return Result::sync;
            }
            if (!storage(m,ring) || !table(ring,m)) return Result::layout;
        }
        return binding.valid() ? Result::passed : Result::binding;
    }

    Result run(const Mode &m) {
        const Result result=exercise(m);
        if (ring.dev==&dev && dev.pci==this) oc_cio2_release(&ring);
        for (unsigned i=0;i<used;++i) {
            if (maps[i].slot) {
                maps[i].release();
                released=false;
            }
        }
        if (!released) return Result::release;
        return binding.valid() ? result : Result::binding;
    }
};
}

Result checkMaps(IOPCIDevice &pci,IOService &owner,const uint64_t &generation) {
    const uint64_t epoch=__atomic_load_n(&generation,__ATOMIC_ACQUIRE);
    const uintptr_t system=systemDomain();
    if (!epoch || !system || (system&7) || pci.isInactive() || owner.isInactive() ||
        owner.getProvider()!=&pci || !pci.isOpen(&owner) ||
        owner.getProperty("IOPCIUseDeviceMapper")!=kOSBooleanTrue) return Result::refused;
    OSObject *parent=pci.copyProperty("iommu-parent");
    auto mapper=OSDynamicCast(IOMapper,parent);
    Result result=Result::refused;
    if (mapper && mapper->metaCast("AppleVTDDeviceMapper") && !mapper->isInactive() &&
        system!=reinterpret_cast<uintptr_t>(mapper) && pci.isOpen(&owner) && !pci.isInactive()) {
        Binding b{pci,owner,*mapper,generation,epoch,pci.getRegistryEntryID(),
                  mapper->getRegistryEntryID(),system,pci.configRead16(kIOPCIConfigCommand)};
        result=Result::binding;
        if (b.valid()) for (const auto &mode:modes) {
            auto s=new Session(b);
            if (!s) { result=Result::memory; break; }
            result=s->run(mode);
            delete s;
            if (result!=Result::passed) break;
        }
        if (result==Result::passed && !b.valid()) result=Result::binding;
    }
    OSSafeReleaseNULL(parent);
    return result;
}
}

#ifdef ORCHARD_MAPPED_VIDEO
#include "MappedCapture.inc"
#else
extern "C" int oc_dma_alloc(oc_dev *d,size_t bytes,oc_dma *slot) {
    return static_cast<orchard::cio2::Session *>(d->pci)->allocate(slot,bytes);
}
extern "C" int oc_dma_free(oc_dev *d,oc_dma *slot) {
    return static_cast<orchard::cio2::Session *>(d->pci)->drop(slot);
}
#endif
