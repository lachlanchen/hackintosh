// SPDX-License-Identifier: MIT
#pragma once
#ifndef ORCHARD_PMU_FENCED
#error "Only the isolated power-observation candidate uses the identity fence"
#endif
#include "PCIState.hpp"
#include "PhysicalBar.hpp"

namespace orchard {
// Only an owned, pending command change gets a short undo window.
// An interrupt never authorizes another BOOT0 read, map or enable.
template<class Adapter> struct IdentityFence : Adapter {
    const PowerDrain &power;
    uint64_t (*now)();
    bool undo=false;

    IdentityFence(IOPCIDevice *pci,IOService *client,const PowerDrain &drain,uint64_t (*clock)())
        : Adapter(pci,client),power(drain),now(clock) {}

    bool valid() const {
        auto live=[&] { return undo ? power.restoring(now) : power.running(); };
        return live() && !this->pci->isInactive() && !this->client->isInactive() &&
               this->client->getProvider()==this->pci &&
               (this->opened ? this->owned() : !this->pci->isOpen()) && live();
    }
    Config sample() { return quietConfig(*this->pci,[&] { return valid(); }); }
    bool safeToRead() const { return !undo && this->opened && valid(); }
    bool openExclusive() { return !this->opened && !undo && valid() && Adapter::openExclusive(); }
    auto descriptor() const { return safeToRead() ? Adapter::descriptor() : nullptr; }
    uint32_t registerValue() const { return safeToRead() ? Adapter::registerValue() : 0; }
    auto firstPage(IODeviceMemory *bar) { return safeToRead() ? Adapter::firstPage(bar) : nullptr; }
    bool mapBAR0Page() {
        const char *error=barPage(*this);
        this->detail=error ? error : "physical-confirmed";
        return !error && safeToRead();
    }
    void beginUndo() { undo=true; }
    bool memoryEnable(bool enable) {
        // The IOKit return value is the previous bit, not success. If entry
        // is denied, report no acquisition. Undo is verified by resampling.
        if (!this->opened || enable==undo || !valid()) return true;
        return Adapter::memoryEnable(enable);
    }
};
}
