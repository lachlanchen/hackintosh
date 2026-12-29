#pragma once
#include "Firmware.hpp"

#ifdef ORCHARD_GP106_NESTED
#if !defined(ORCHARD_COLD_SURFACE) || defined(ORCHARD_EFI_CACHE_SURVEY) || defined(ORCHARD_BANK_REPLAY)
#error "Nested GP106 records require a distinct, non-boot Surface build"
#endif
#endif

#if defined(ORCHARD_HOST_PREOS) && !defined(ORCHARD_EFI_PACKING)
#error "The saved PRE_OS comparison needs the isolated packing survey"
#endif

#ifdef ORCHARD_COLD_SURFACE
#if !defined(ORCHARD_COLD_SERVICE) || !defined(ORCHARD_COLD_BANK) || !defined(ORCHARD_DMEM_WORDS)
#error "The Surface bank requires the separate cold service and word placement checks"
#endif
#endif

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
#if defined(ORCHARD_EFI_PACKING) || defined(ORCHARD_COLD_SURFACE) || \
    (defined(ORCHARD_BANK_REPLAY) && defined(ORCHARD_DMEM_WORDS))
#define ORCHARD_COMPARE_PACKING
// Never used as firmware authorization. One bit per observed difference.
enum PackingConflict : uint32_t {
    tableTail=1, scriptTail=2, bootStatus=4, sourcePointers=8,
    tableSpan=16, codeTransfer=32, dataTransfer=64, dataOrigin=128, dataGap=256,
    preosWord=512
};
#endif
#ifdef ORCHARD_EFI_PACKING
#if defined(KERNEL) || !defined(ORCHARD_EFI_CHAIN) || defined(ORCHARD_COLD_JOB) || defined(ORCHARD_BANK_REPLAY)
#error "Only compare a memory cache in the isolated diagnostic"
#endif
#endif
#if defined(ORCHARD_EFI_CACHE_SURVEY) || defined(ORCHARD_EFI_CACHE)
// Evidence only. This second reader never returns a layout or board bytes.
#ifdef ORCHARD_EFI_CHAIN
struct CacheGeometry {
    uint32_t banks=0, init=0, combined=0;
#ifdef ORCHARD_EFI_PACKING
    enum class Check : uint8_t { unavailable, biosConflict, pointers, measured };
    Check check=Check::unavailable;
    bool biosData=false;
    uint32_t conflicts=0;
#ifdef ORCHARD_HOST_PREOS
    bool nested=false;
    bool opaquePreos=false;
    // Aggregate source/coverage differences only. No firmware words or offsets.
    struct ProgramReview {
        uint32_t tags=0, instructionWords=0, zeroWords=0, dataWords=0;
    } preosProgram{};
    struct WordReview : ProgramReview {
        struct Extra {
            uint32_t bytes=0, nonzero=0, claimed=0;
            bool overlapsToken=false;
        };
        Extra table{}, script{}, stagedOnly{};
        uint32_t trailingZeros=0, directCount=0;
        bool firstDevinit=false, available=false;
    } words{};
#endif
#endif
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
