// SPDX-License-Identifier: MIT
#pragma once
#include "ApertureCard.hpp"
#include "PhysicalBar.hpp"

namespace {
struct PhysicalCard : Card {
    const char *detail="not-attempted";
    PhysicalCard(IOPCIDevice *device, IOService *owner) : Card{device,owner} {}

    bool owned() const {
        return opened && !pci->isInactive() && !client->isInactive() &&
               client->getProvider()==pci && pci->isOpen(client);
    }
#ifdef ORCHARD_WORD_REVIEW
    orchard::WordChange changeDecode(orchard::Config idle,bool enable,const orchard::PowerDrain &window) {
        auto expected=idle;
        if (!enable) expected.command|=2;
        if (!orchard::commandWindow(window,enable) || !owned() || !orchard::same(sample(),expected))
            return orchard::WordChange::denied;
        return orchard::decodeWord(*pci,idle.command,enable,[&] {
            return owned() && orchard::commandWindow(window,enable);
        });
    }
#endif
    IODeviceMemory *descriptor() const {
        return owned() ? pci->getDeviceMemoryWithRegister(kIOPCIConfigBaseAddress0) : nullptr;
    }
    UInt32 registerValue() const { return pci->configRead32(kIOPCIConfigBaseAddress0); }
    template<class T> bool matches(T *object, UInt32 raw, unsigned expected) const {
        IOByteCount length=0;
        const auto physical=object->getPhysicalSegment(0,&length,kIOMemoryMapperNone);
        return physical==raw && length==expected;
    }
    IOMemoryMap *firstPage(IODeviceMemory *bar) {
        if (page || !owned()) return nullptr;
        page=bar->createMappingInTask(kernel_task,0,kIOMapAnywhere|kIOMapReadOnly|
                                      kIOMapInhibitCache|kIOMapUnique,0,4096);
        return page;
    }
    bool readOnly(IOMemoryMap *map) const {
        return map->getAddressTask()==kernel_task &&
               (map->getMapOptions()&(kIOMapReadOnly|kIOMapCacheMask))==(kIOMapReadOnly|kIOMapInhibitCache);
    }
    bool mapBAR0Page() {
        const char *error=orchard::barPage(*this);
        detail=error ? error : "physical-confirmed";
        return !error;
    }
    bool dropPage() {
        if (!page) return true;
        const auto status=page->unmap();
        page->release();
        page=nullptr;
        return status==kIOReturnSuccess;
    }
};
}
