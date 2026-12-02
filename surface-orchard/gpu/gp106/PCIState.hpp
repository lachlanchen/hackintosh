#pragma once
#include "Aperture.hpp"
#include <IOKit/pci/IOPCIDevice.h>

namespace orchard {
inline Config pciState(IOPCIDevice *pci) {
    if (pci->isInactive() || !endpoint(pci->configRead32(kIOPCIConfigVendorID),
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
}
