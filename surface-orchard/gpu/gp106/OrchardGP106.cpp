#include <IOKit/IOService.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/pci/IOPCIDevice.h>
#include <libkern/OSByteOrder.h>
#include <libkern/c++/OSData.h>
#include <mach/task.h>
#include "Identity.hpp"

class OrchardGP106Identity : public IOService {
    OSDeclareDefaultStructors(OrchardGP106Identity)
public:
    bool start(IOService *provider) override;
};
OSDefineMetaClassAndStructors(OrchardGP106Identity, IOService)

static bool intendedCard(IOPCIDevice *pci) {
    return !pci->isInactive() && orchard::endpoint(pci->configRead32(kIOPCIConfigVendorID),
        pci->configRead32(kIOPCIConfigSubSystemVendorID), pci->configRead32(kIOPCIConfigRevisionID),
        pci->getBusNumber(), pci->getDeviceNumber(), pci->getFunctionNumber());
}

static bool canRead(IOPCIDevice *pci) {
    UInt8 cap = 0;
    pci->findPCICapability(kIOPCIPowerManagementCapability, &cap);
    if (cap < 0x40 || cap > 0xf8 || (cap & 3) ||
        pci->configRead8(cap) != kIOPCIPowerManagementCapability) return false;
    return orchard::reachable(pci->configRead16(kIOPCIConfigCommand), cap,
                              pci->configRead16(cap + 4));
}

bool OrchardGP106Identity::start(IOService *provider) {
    auto pci = OSDynamicCast(IOPCIDevice, provider);
    if (!pci) return false;
    auto marker = OSDynamicCast(OSData, pci->getProperty("orchard,gp106-id-trial"));
    const UInt8 yes = 1;
    if (!marker || !marker->isEqualTo(&yes, 1) || !intendedCard(pci) ||
        !IOService::start(provider)) return false;

    const char *state = "memory-decode-or-D0-unavailable";
    if (canRead(pci)) {
        auto bar = pci->getDeviceMemoryWithRegister(kIOPCIConfigBaseAddress0);
        state = "BAR0-unavailable";
        if (bar && bar->getLength() == 0x1000000) {
            auto map = bar->createMappingInTask(kernel_task, 0, kIOMapAnywhere | kIOMapReadOnly |
                kIOMapInhibitCache | kIOMapUnique, 0, 4096);
            state = "page-mapping-unavailable";
            if (map) {
                state = "card-or-power-state-changed";
                if (map->getLength() == 4096 && map->getVirtualAddress() &&
                    intendedCard(pci) && canRead(pci)) {
                    // The sole MMIO access: PMC_BOOT_0, read once. No user mapping or retries.
                    auto value = OSReadLittleInt32(reinterpret_cast<const volatile void *>(
                        map->getVirtualAddress()), 0);
                    setProperty("OrchardBoot0", static_cast<unsigned long long>(value), 32);
                    state = orchard::gp106(value) ? "GP106-identified" : "unexpected-hardware-id";
                }
                map->release();
            }
        }
    }
    setProperty("OrchardIdentityState", state);
    registerService();
    return true;
}
