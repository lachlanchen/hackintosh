// SPDX-License-Identifier: MIT
#pragma once
#include "FrameProbe.hpp"
#include "PCIState.hpp"
#include <IOKit/IOMapper.h>
#include <IOKit/IOMemoryDescriptor.h>

namespace orchard::pascal::frame {
// The provider stays open for the lifetime of the borrowed descriptor.
// Callers enforce their own exact PCI command, not just memory decode.
inline Config barState(const Device &d,uint64_t generation,uint32_t base,IODeviceMemory *&bar) {
    constexpr Config no{false,0xffff,-1};
    if (__atomic_load_n(&d.epoch,__ATOMIC_ACQUIRE)!=generation || d.owner.isInactive() ||
        d.pci.isInactive() || d.owner.getProvider()!=&d.pci || !d.pci.isOpen(&d.owner) ||
        d.mapper.isInactive() || d.mapper.getPageSize()!=4096 ||
        !d.mapper.metaCast("AppleVTDDeviceMapper")) return no;
    OSObject *parent=d.pci.copyProperty("iommu-parent");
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
}
