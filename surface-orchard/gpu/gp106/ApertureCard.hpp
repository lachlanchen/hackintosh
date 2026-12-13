#pragma once
#include "Aperture.hpp"
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/pci/IOPCIDevice.h>
#include <libkern/OSByteOrder.h>
#include <mach/task.h>

namespace {
struct Card {
    IOPCIDevice *pci;
    IOService *client;
    bool opened = false;
    IOMemoryMap *page = nullptr;
    orchard::Config sample() {
        if (pci->isInactive() || !orchard::endpoint(pci->configRead32(kIOPCIConfigVendorID),
                pci->configRead32(kIOPCIConfigSubSystemVendorID), pci->configRead32(kIOPCIConfigRevisionID),
                pci->getBusNumber(), pci->getDeviceNumber(), pci->getFunctionNumber()))
            return {false, 0xffff, -1};
        UInt16 command = pci->configRead16(kIOPCIConfigCommand);
        UInt8 pos = 0;
        int power = -1;
        if (pci->findPCICapability(kIOPCIPowerManagementCapability, &pos) &&
            pos >= 0x40 && pos <= 0xf8 && !(pos & 3) &&
            pci->configRead8(pos) == kIOPCIPowerManagementCapability) {
            UInt16 csr = pci->configRead16(pos + 4);
            if (csr != 0xffff) power = csr & 3;
        }
        return {true, command, power};
    }
    bool openExclusive() { return opened = !pci->isOpen() && pci->open(client); }
    bool mapBAR0Page() {
        auto bar = pci->getDeviceMemoryWithRegister(kIOPCIConfigBaseAddress0);
        UInt32 raw = pci->configRead32(kIOPCIConfigBaseAddress0);
        if (!bar || !raw || (raw & 15) || bar->getLength() != 0x1000000 ||
            bar->getPhysicalAddress() != raw) return false;
        page = bar->createMappingInTask(kernel_task, 0, kIOMapAnywhere | kIOMapReadOnly |
            kIOMapInhibitCache | kIOMapUnique, 0, 4096);
        return page && page->getLength() == 4096 && page->getVirtualAddress();
    }
    bool memoryEnable(bool yes) { return pci->setMemoryEnable(yes); }
    UInt32 readBoot0() {
        return OSReadLittleInt32(reinterpret_cast<const volatile void *>(page->getVirtualAddress()), 0);
    }
    ~Card() {
        if (page) page->release();
        if (opened) pci->close(client);
    }
};
}
