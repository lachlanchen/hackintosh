// SPDX-License-Identifier: MIT
#pragma once
#include "Vbios.hpp"

#if defined(ORCHARD_BOARD_OWNER) || defined(ORCHARD_BOARD_WINDOW) || defined(ORCHARD_BOARD_AUDIT)
#error "The read-only survey must never return a programming layout"
#endif
#if defined(ORCHARD_COLD_BANK) == defined(ORCHARD_BANK_REPLAY)
#error "Choose exactly one bank consumer"
#endif
#if defined(ORCHARD_COLD_BANK) && !defined(ORCHARD_COLD_JOB)
#error "Separate, non-boot cold worker only"
#endif
#if defined(ORCHARD_BANK_REPLAY) && defined(KERNEL)
#error "Caller-provided reference pins are for host replay only"
#endif

namespace orchard::vbios {
// Digest covers the whole independent reference, including all unused
// bytes. For a 512 KiB reference the remaining aperture must mirror it.
struct BankReference {
    uint32_t span;
    uint16_t extension, banks;
    uint8_t digest[32];
};
#ifdef ORCHARD_COLD_BANK
extern const BankReference catalog;
#else
Result reviewBank(firmware::Bytes, const BankReference &, Layout &);
#ifdef ORCHARD_DMEM_WORDS
// The Surface has an explicit zero BIT product. Report only sizes and
// categorical disagreement, never a programmable layout or ROM bytes.
enum PackingConflict : uint32_t {
    tableTail=1, scriptTail=2, bootStatus=4, sourcePointers=8,
    tableSpan=16, codeTransfer=32, dataTransfer=64, dataOrigin=128, dataGap=256
};
struct SurfaceMinimum { uint32_t imem, dmem, preos, conflicts; };
bool compareSurfaceBank(firmware::Bytes, const BankReference &, SurfaceMinimum &);
#endif
#endif
}
