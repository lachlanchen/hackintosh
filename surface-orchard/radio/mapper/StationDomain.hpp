// SPDX-License-Identifier: MIT
#pragma once
#include "RadioMapper.hpp"
#include <IOKit/pci/IOPCIDevice.h>
#include <IOKit/IOMapper.h>
#include <IOKit/IODMACommand.h>

namespace orchard::radio {
// One retained device domain per controller lifetime. The driver stops
// the interrupt and drains its firmware and MLAN owners before detach.
class StationDomain {
    IOPCIDevice *pci = nullptr;
    IOService *client = nullptr;
    IOMapper *mapper = nullptr;
    uintptr_t system = 0;
    uint64_t endpoint = 0, domain = 0, generation = 1;

    bool hold = false;
    bool changedMemory = false;

    bool owned() const {
        return pci && client && !pci->isInactive() && pci->isOpen(client) &&
               pci->getRegistryEntryID() == endpoint && client->getProvider() == pci &&
               pci->configRead32(kIOPCIConfigVendorID) == 0x2b3811ab &&
               pci->configRead32(kIOPCIConfigSubSystemVendorID) == 0x045e0007;
    }

    static uintptr_t currentSystem() {
        return reinterpret_cast<uintptr_t>(__atomic_load_n(&IOMapper::gSystem, __ATOMIC_ACQUIRE));
    }

public:
    StationDomain() = default;
    StationDomain(const StationDomain &) = delete;
    StationDomain &operator=(const StationDomain &) = delete;

    // A notification may arrive while an allocation sleeps. No rearm:
    // parts of an old station must never migrate to a second mapping.
    void invalidate() { __atomic_store_n(&generation, 0, __ATOMIC_RELEASE); }
    bool live() const { return __atomic_load_n(&generation, __ATOMIC_ACQUIRE) == 1; }

    void detach() {
        invalidate();
        if (changedMemory && !quarantined() && owned() &&
            (pci->configRead16(kIOPCIConfigCommand) & ~0x400u) == 2u) {
            pci->setMemoryEnable(false);
            if (!owned() || (pci->configRead16(kIOPCIConfigCommand) & ~0x400u))
                __atomic_store_n(&hold, true, __ATOMIC_RELEASE);
        }
        OSSafeReleaseNULL(mapper);
        pci = nullptr;
        client = nullptr;
    }

    bool sameBinding() const {
        if (!live() || !mapper || currentSystem() != system ||
            pci->isInactive() || client->isInactive() || client->getProvider() != pci ||
            pci->getRegistryEntryID() != endpoint || !pci->isOpen(client) ||
            client->getProperty("IOPCIUseDeviceMapper") != kOSBooleanTrue ||
            mapper->isInactive() || mapper->getRegistryEntryID() != domain ||
            mapper->getPageSize() != pageBytes) return false;
        OSObject *parent = pci->copyProperty("iommu-parent");
        const bool same = parent == mapper;
        OSSafeReleaseNULL(parent);
        return same && pci->isOpen(client) && !pci->isInactive() && !client->isInactive() &&
               currentSystem() == system && live();
    }

    bool current() {
        if (sameBinding()) return true;
        invalidate();
        return false;
    }

    bool bind(IOPCIDevice &device, IOService &owner) {
        if (pci || !live() || !device.isOpen(&owner) || owner.getProvider() != &device) return false;
        pci = &device;
        client = &owner;
        endpoint = pci->getRegistryEntryID();
        system = currentSystem();
        OSObject *parent = pci->copyProperty("iommu-parent");
        mapper = OSDynamicCast(IOMapper, parent);
        if (!mapper) {
            OSSafeReleaseNULL(parent);
            detach();
            return false;
        }
        // The copyProperty retain now belongs to mapper, including
        // throughout qualification and every allocation until detach().
        domain = mapper->getRegistryEntryID();
        if (!system || (system & 7u) || system == reinterpret_cast<uintptr_t>(mapper) ||
            !mapper->metaCast("AppleVTDDeviceMapper") || !endpoint ||
#ifndef ORCHARD_DOMAIN_LEASE
            !domain ||
#endif
            endpoint == domain ||
            !current() || qualify(device, owner, generation) != Result::passed || !current()) {
            detach();
            return false;
        }
        return true;
    }

    // Slow path only: do not acquire the PCI open lock on every register access.
    bool decoded(bool active) {
        UInt8 pm = 0;
        if (!current() || !owned() ||
            !pci->findPCICapability(kIOPCIPowerManagementCapability, &pm) ||
            pm < 0x40 || pm > 0xf8 || (pm & 3) ||
            pci->configRead8(pm) != kIOPCIPowerManagementCapability ||
            (pci->configRead16(pm+4) & 3)) return false;
        const UInt16 command = pci->configRead16(kIOPCIConfigCommand);
        return (command & ~0x400u) == (active ? 6u : 2u) && current();
    }

    bool decode() {
        if (!current() || !owned() || changedMemory) return false;
        const auto command = pci->configRead16(kIOPCIConfigCommand);
        if ((command & ~0x402u) || !current()) return false;
        if (!(command & 2)) {
            changedMemory = true;
            pci->setMemoryEnable(true);
        }
        return decoded(false);
    }

    // Only clear a bit on our own endpoint. If removal or a failed
    // readback makes completion ambiguous, pin outstanding DMA backing.
    bool quiesce() {
        bool safe = owned();
        if (safe) {
            const auto command = pci->configRead16(kIOPCIConfigCommand);
            if (!(command & ~0x406u) && (command & 4)) pci->setBusMasterEnable(false);
            safe = owned() && !(pci->configRead16(kIOPCIConfigCommand) & ~0x402u);
        }
        if (!safe) {
            __atomic_store_n(&hold, true, __ATOMIC_RELEASE);
            invalidate();
        }
        return safe;
    }
    bool quarantined() const { return __atomic_load_n(&hold, __ATOMIC_ACQUIRE); }

    bool arm() {
        if (!decoded(false)) return false;
        pci->setBusMasterEnable(true);
        if (decoded(true)) return true;
        invalidate();
        quiesce();
        return false;
    }

    IODMACommand *command(uint32_t bytes) {
        if (!bytes || bytes > 32768 || !current()) return nullptr;
        const uint32_t limit = (bytes + pageBytes - 1) & ~(pageBytes - 1);
        auto *result = IODMACommand::withSpecification(kIODMACommandOutputHost64, 32, bytes,
            IODMACommand::kMapped, limit, blockBytes, mapper);
        if (!current()) {
            OSSafeReleaseNULL(result);
        }
        return result;
    }
};
}
