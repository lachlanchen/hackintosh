// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

namespace orchard { namespace fusion {

// The DMA domain stays translated. Only compare PCI configuration with
// *CPU* physical segments, and bind both register and index to one object.
template<class PCI, class State, class Count>
bool stationBars(PCI &pci, State &state, Count noMapper) {
    constexpr uint64_t span=1u<<20;
    if (state.resourceStatus || pci.getDeviceMemoryCount()!=2 ||
        state.bars[4].present || state.bars[5].present) return false;
    state.resourceCount=2;
    for (unsigned slot=0; slot<=2; slot+=2) {
        auto &bar=state.bars[slot];
        const uint64_t base=bar.configValue & ~uint64_t(15);
        const uint8_t reg=static_cast<uint8_t>(0x10+4*slot);
        if (!base || (bar.configValue & (span-1))!=12 || !bar.present ||
            !bar.isMemory || !bar.is64Bit || !state.bars[slot+1].isContinuation ||
            (slot && bar.configValue==state.bars[0].configValue)) return false;
        auto *memory=pci.getDeviceMemoryWithRegister(reg);
        if (!memory || memory->getLength()!=span) return false;
        const bool first=pci.getDeviceMemoryWithIndex(0)==memory;
        if (first==(pci.getDeviceMemoryWithIndex(1)==memory)) return false;
        const unsigned index=first ? 0 : 1;
        auto &resource=state.resources[index];
        decltype(memory->getLength()) bytes=0;
        if (resource.claimed || memory->getPhysicalSegment(0,&bytes,noMapper)!=base ||
            bytes!=span) return false;
        bar.directMap=pci.mapDeviceMemoryWithIndex(index);
        auto *map=bar.directMap;
        if (!map || !map->getVirtualAddress() || map->getLength()!=span ||
            map->getMemoryDescriptor()!=memory ||
            pci.getDeviceMemoryWithRegister(reg)!=memory ||
            pci.getDeviceMemoryWithIndex(index)!=memory ||
            pci.configRead32(reg)!=bar.rawLow || pci.configRead32(reg+4)!=bar.rawHigh)
            return false; // Caller unwinds both maps, including any partial second one.
        resource.physicalAddress=base;
        resource.length=bar.length=span;
        resource.claimed=true;
        bar.mappedPtr=reinterpret_cast<volatile void *>(map->getVirtualAddress());
        bar.mappedResource=index;
        bar.mappingStatus="indexed-resource";
    }
    return pci.getDeviceMemoryCount()==2;
}

} }
