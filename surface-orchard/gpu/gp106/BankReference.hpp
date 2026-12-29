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
#if defined(ORCHARD_NESTED_COPY)
#if !defined(ORCHARD_GP106_NESTED) || !defined(ORCHARD_COLD_COPY) || !defined(ORCHARD_COLD_WATCH) || \
    !defined(ORCHARD_COLD_OPEN) || !defined(ORCHARD_NESTED_LOAD)
#error "The nested handoff requires the power-subscribed owner and stopped load receipt"
#endif
#endif
#if defined(ORCHARD_GP106_NESTED) && (!defined(ORCHARD_COLD_BANK) || !defined(ORCHARD_COLD_SURFACE) || \
    !defined(ORCHARD_DMEM_WORDS) || (defined(ORCHARD_COLD_COPY) != defined(ORCHARD_NESTED_COPY)))
#error "Separate nested ROM consumer, never a staged-copy profile"
#endif

namespace orchard::vbios {
// Digest covers the whole independent reference, including all unused
// bytes. For a 512 KiB reference the remaining aperture must mirror it.
struct BankReference {
    uint32_t span;
    uint16_t extension, banks;
    uint8_t digest[32];
};
#ifdef ORCHARD_GP106_NESTED
// A pin for the original EFI-first chain cannot authorize an NPDE tree.
extern const BankReference nestedCatalog;
#ifndef KERNEL
struct NestedCounts {
    uint32_t codeBlocks, initialWords, tableWords, scriptWords, skippedBytes, finalPadding;
};
bool nestedSurvey(firmware::Bytes, NestedCounts &);
// Host-only predicate. Never export a programmable layout to the caller.
bool nestedFixtureAgrees(firmware::Bytes, const BankReference &);
#endif
#elif defined(ORCHARD_COLD_SURFACE)
// Never interpret a generic pin as consent for a different board layout.
extern const BankReference surfaceCatalog;
#ifndef KERNEL
// The mutation suite checks layout rejection separately from stale pins.
bool surfaceFixtureAgrees(firmware::Bytes, const BankReference &);
#endif
#elif defined(ORCHARD_COLD_BANK)
extern const BankReference catalog;
#else
Result reviewBank(firmware::Bytes, const BankReference &, Layout &);
#ifdef ORCHARD_DMEM_WORDS
// The Surface has an explicit zero BIT product. Report only sizes and
// categorical disagreement, never a programmable layout or ROM bytes.
struct SurfaceMinimum { uint32_t imem, dmem, preos, conflicts; };
bool compareSurfaceBank(firmware::Bytes, const BankReference &, SurfaceMinimum &);
#endif
#endif
}
