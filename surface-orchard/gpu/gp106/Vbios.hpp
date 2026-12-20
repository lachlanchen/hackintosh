#pragma once
#include "Firmware.hpp"

namespace orchard {
namespace vbios {
// Offline metadata only. No returned pointer, firmware payload or upload
// operation. A PCI device ID match does not establish board provenance.
constexpr uint32_t maxBytes = 2 * 1024 * 1024;
struct Extent {
    uint32_t offset, bytes; // file offsets, after PCI image translation
};
struct Application {
    Extent boot, code, data;
    uint32_t entry, args, imem, dmem;
};
struct Layout {
    Extent primary, extension, bit, directory, tables, scripts;
    uint32_t images, version;
    uint8_t oem;
    Application devinit, preos;
    uint32_t tableBase, scriptBase; // PMU data-memory offsets, not physical host addresses
};
enum class Result : uint8_t {
    malformed, wrongDevice, ambiguous, checksum, missingBit, unsupportedBit,
    initData, falconTable, application, layoutOnly
};

Result inspect(firmware::Bytes input, Layout &output);
#if defined(ORCHARD_EFI_CACHE_SURVEY) || defined(ORCHARD_EFI_CACHE)
// Evidence only. This second reader never returns a layout or board bytes.
#ifdef ORCHARD_EFI_CHAIN
struct CacheGeometry {
    uint32_t banks=0, init=0, combined=0;
};
bool surfaceCacheRecord(firmware::Bytes input,CacheGeometry *summary=nullptr);
#else
bool surfaceCacheRecord(firmware::Bytes input);
#endif
#endif
#ifdef ORCHARD_BOARD_OWNER
#ifdef ORCHARD_BOARD_TRAILER
struct TrailerSizing {
    uint32_t init, combined;
#ifdef ORCHARD_BOARD_SHAPE
    uint32_t shape=0, product=0, infoDevice=0;
#endif
};
Result inspectBoard(firmware::Bytes input, Layout &output, const char *&reason,
                    uint32_t *evidence=nullptr, TrailerSizing *sizing=nullptr);
#elif defined(ORCHARD_BOARD_PROOF)
Result inspectBoard(firmware::Bytes input, Layout &output, const char *&reason, uint32_t *evidence=nullptr);
#else
Result inspectBoard(firmware::Bytes input, Layout &output, const char *&reason);
#endif
#endif
#ifdef ORCHARD_BOARD_AUDIT
// A read plan only, not layout evidence. The rest of the ROM must still
// be scanned for additional primary signatures at every 512-byte boundary.
bool closedPrefix(firmware::Bytes input);
#endif
}
}
