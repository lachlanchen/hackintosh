#pragma once
#include "Aperture.hpp"
#include <IOKit/pci/IOPCIDevice.h>

namespace orchard {
#if defined(ORCHARD_PMU_FENCED) || defined(ORCHARD_NESTED_COPY) || defined(ORCHARD_CARD_WINDOW)
// Keep the access order explicit. An IOKit call may race a power callback;
// a rejected sample must not finish reading the rest of the configuration.
template<class Permit,class Accept>
inline Config checkedConfig(IOPCIDevice &pci,Permit permit,Accept accept) {
    constexpr Config no{false,0xffff,-1};
    if (!permit()) return no;
    const auto vendor=pci.configRead32(kIOPCIConfigVendorID);
    if (vendor!=0x1c2010de || !permit()) return no;
    const auto subsystem=pci.configRead32(kIOPCIConfigSubSystemVendorID);
    if (subsystem!=0x00241414 || !permit()) return no;
    const auto revision=pci.configRead32(kIOPCIConfigRevisionID);
    if (!permit()) return no;
    const auto bus=pci.getBusNumber();
    if (!permit()) return no;
    const auto device=pci.getDeviceNumber();
    if (!permit()) return no;
    const auto function=pci.getFunctionNumber();
    if (!endpoint(vendor,subsystem,revision,bus,device,function) || !permit()) return no;
    const uint16_t command=pci.configRead16(kIOPCIConfigCommand);
    if (!accept(command)) return no;
    UInt8 pos=0;
    if (!permit() || !pci.findPCICapability(kIOPCIPowerManagementCapability,&pos) ||
        pos<0x40 || pos>0xf8 || (pos&3) || !permit() ||
        pci.configRead8(pos)!=kIOPCIPowerManagementCapability || !permit()) return no;
    const auto csr=pci.configRead16(pos+4);
    return !(csr&3) && permit() ? Config{true,command,0} : no;
}

#ifdef ORCHARD_NESTED_COPY
// Only the separate copy owner switches 0 -> 2 -> 6 and back.
// Both sides of each edge compare against the original isolation record.
template<class Device>
inline Config copyConfig(const Device &d,uint64_t generation) {
    auto current=[&] {
        return __atomic_load_n(&d.epoch,__ATOMIC_ACQUIRE)==generation &&
            !d.owner.isInactive() && !d.pci.isInactive() && (!d.fence || d.fence->intact());
    };
    return checkedConfig(d.pci,current,[](uint16_t word) { return word==0 || word==2 || word==6; });
}
#else
template<class Permit>
inline Config fencedConfig(IOPCIDevice &pci,uint16_t command,Permit permit) {
    return checkedConfig(pci,permit,[&](uint16_t word) {
        return word==command && word!=0xffff && (word&2);
    });
}

// The identity and host-memory checks also sample with BAR decoding off.
// Never accept bus mastering or unrelated command bits during this probe.
template<class Permit>
inline Config quietConfig(IOPCIDevice &pci,Permit permit) {
    return checkedConfig(pci,permit,[](uint16_t word) { return !(word&~0x402u); });
}
#endif
#endif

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
