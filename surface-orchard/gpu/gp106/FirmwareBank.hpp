#pragma once
#include "Firmware.hpp"

namespace orchard {
namespace firmware {

// GP106, SEC2 revision 1. No physical addresses, signature changes or PCI
// operations. Input buffers must already have passed the whole-file hashes.
struct Components {
    Bytes loadBoot, load, unloadBoot, unload;
    Bytes descriptor, sec2Image, sec2Signature;
    struct Graphics { Bytes boot, code, data, signature; } fecs, gpccs;
};

bool layout(const Components &c, Image (&images)[3], Plan &p);
bool stageBank(const Components &c, uint8_t *out, size_t bytes);

// Pure address arithmetic for an offline two-bank allocation model. The
// caller's interval is not proof of ownership, VRAM size or hardware access.
struct BankPlacement {
    uint64_t shadowStart, allocationBytes, memoryLimit;
    bool valid() const {
        // Even the exclusive end must fit in 32 bits of 256-byte units.
        constexpr uint64_t maxEnd = uint64_t(UINT32_MAX) << 8;
        return shadowStart && shadowStart % Plan::bankBytes == 0 &&
               allocationBytes == 2*Plan::bankBytes && shadowStart <= maxEnd - allocationBytes &&
               shadowStart + allocationBytes <= memoryLimit;
    }
};
bool stagePlacedBank(const Components &c, BankPlacement region, uint8_t *out, size_t bytes);

// Host-only representations. Neither the descriptors nor the IMEM loaders
// belong in the two WPR banks. The pages use separate virtual addresses.
struct BootstrapMapping {
    uint64_t loadVA, unloadVA;
};
struct Bootstrap {
    uint8_t loadPages[5*4096], unloadPages[4096];
    uint8_t sec2Boot[512], pmuBoot[512];
    uint8_t sec2Dmem[76], pmuDmem[76];
    uint32_t sec2Start, pmuStart;
};
static_assert(sizeof(Bootstrap) == 25760, "offline GP106 HS layout");
bool stageBootstrap(const Components &c, BankPlacement region, BootstrapMapping mapping,
                    Bootstrap &output);

} // namespace firmware
} // namespace orchard
