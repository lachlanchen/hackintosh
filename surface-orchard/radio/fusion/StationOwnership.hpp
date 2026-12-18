// SPDX-License-Identifier: GPL-2.0-only
#pragma once

namespace orchard::fusion {
// IOPCIDevice copies the client's mapper request onto itself in handleOpen.
// A closed endpoint must not carry it; an open endpoint must belong to us.
template<class PCI,class Client,class TrueValue>
inline bool mapperOwner(PCI &pci,Client *owner,TrueValue yes) {
    const auto flag=pci.getProperty("IOPCIUseDeviceMapper");
    if (!owner) return !flag && !pci.isOpen();
    return flag==yes && pci.isOpen(owner) && !owner->isInactive() &&
        owner->getProvider()==&pci && owner->getProperty("IOPCIUseDeviceMapper")==yes &&
        !pci.isInactive() && pci.isOpen(owner) && pci.getProperty("IOPCIUseDeviceMapper")==yes;
}
}
