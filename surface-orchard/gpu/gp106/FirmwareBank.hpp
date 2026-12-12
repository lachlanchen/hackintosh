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
};
bool stagePlacedBank(const Components &c, BankPlacement region, uint8_t *out, size_t bytes);

} // namespace firmware
} // namespace orchard
