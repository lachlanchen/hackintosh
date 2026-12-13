// SPDX-License-Identifier: MIT
#include "FrameProbe.hpp"
#include "PCIState.hpp"
#include <IOKit/IOMapper.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <mach/task.h>

namespace orchard::pascal::frame {
namespace {
// The caller owns a quiesced, already decoded GP106. No fallback mapper,
// power transition or method to enable decode exists in this adapter.
struct Source {
    Device d;
    IODeviceMemory *bar=nullptr;
    IOMemoryMap *boot=nullptr,*pfb=nullptr;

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
        if (!current || current->getLength()!=0x1000000 || current->getPhysicalAddress()!=base ||
            (bar && bar!=current)) return no;
        bar=current; // borrowed from the open provider
        return __atomic_load_n(&d.epoch,__ATOMIC_ACQUIRE)==generation ? c : no;
    }

    View identity() { return map(boot,0); }
    View size() { return map(pfb,sizePage); }
    bool release() {
        const bool a=drop(pfb);
        const bool b=drop(boot);
        return a && b;
    }
private:
    View map(IOMemoryMap *&m,uint32_t offset) {
        if (!bar || m) return {};
        constexpr IOOptionBits mode=kIOMapReadOnly|kIOMapInhibitCache;
        m=bar->createMappingInTask(kernel_task,0,kIOMapAnywhere|kIOMapUnique|mode,offset,4096);
        if (!m || m->getAddressTask()!=kernel_task ||
            (m->getMapOptions()&(kIOMapReadOnly|kIOMapCacheMask))!=mode) return {};
        return {reinterpret_cast<const volatile uint32_t *>(m->getVirtualAddress()),
                m->getPhysicalAddress(),m->getLength()};
    }
    static bool drop(IOMemoryMap *&m) {
        if (!m) return true;
        const auto status=m->unmap();
        OSSafeReleaseNULL(m);
        return status==kIOReturnSuccess;
    }
};
}

bool measure(Probe &probe,Device device,Lease lease,Reading &out) {
    Source source{device};
    return probe.take(source,lease,out);
}
}
