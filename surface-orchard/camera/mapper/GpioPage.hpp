#pragma once

namespace orchard::cio2 {
// GPIO registers are CPU MMIO. Never use a DMA address for the ACPI
// resource comparison, or these addresses for frame buffers.
template<class Memory>
bool gpioPhysical(Memory *memory, uint64_t expected, IOByteCount size) {
    IOByteCount span=0;
    return memory && memory->getLength()==size &&
           memory->getPhysicalSegment(0,&span,kIOMemoryMapperNone)==expected && span==size;
}

template<class Device,class Map>
const char *gpioPage(Device &dev,unsigned index,Map *&page) {
    constexpr uint64_t bases[]={0xfdaf0000u,0xfdae0000u,0xfdac0000u};
    if (index>=3 || page || dev.isInactive()) return "GPIO provider unavailable";
    const auto base=bases[index];
    auto *bar=dev.getDeviceMemoryWithIndex(index);
    if (!gpioPhysical(bar,base,65536)) return "GPIO resource mismatch";
    // The caller owns the map on all subsequent exits, including refusal.
    page=bar->createMappingInTask(kernel_task,0,kIOMapAnywhere|kIOMapInhibitCache|kIOMapUnique,0,4096);
    if (!page) return "GPIO page unavailable";
    if (page->getAddressTask()!=kernel_task ||
        (page->getMapOptions()&(kIOMapCacheMask|kIOMapReadOnly))!=kIOMapInhibitCache)
        return "GPIO page protection";
    const auto address=page->getVirtualAddress();
    if (!address || (address&4095) || !gpioPhysical(page,base,4096)) return "GPIO page mismatch";
    if (dev.isInactive() || dev.getDeviceMemoryWithIndex(index)!=bar || !gpioPhysical(bar,base,65536))
        return "GPIO resource changed";
    return nullptr;
}
}
