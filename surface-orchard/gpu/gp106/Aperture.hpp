#pragma once
#include "Identity.hpp"
#ifdef ORCHARD_POWER_DRAIN
#include "PowerDrain.hpp"
#endif
#ifdef ORCHARD_WORD_REVIEW
#if !defined(ORCHARD_POWER_DRAIN) || !defined(ORCHARD_BOARD_AUDIT)
#error "Command-only review requires the power-aware audit"
#endif
#include "WordDecode.hpp"
#endif

namespace orchard {
struct Config {
    bool card;
    uint16_t command;
    int power; // -1 if there is no readable, aligned PCI PM capability.
};
struct Evidence {
    Config initial{false, 0xffff, -1};
    uint32_t boot0 = 0;
    bool read = false, changed = false, restored = false;
};
inline const char *blocked(Config s) {
    if (!s.card || s.command == 0xffff) return "pci-config-unavailable";
    if (s.power < 0) return "power-capability-unavailable";
    if (s.power != 0) return "not-in-D0";
    return nullptr;
}
inline bool same(Config a, Config b) {
    return a.card == b.card && a.command == b.command && a.power == b.power;
}

// Adapter owns the PCI session and one read-only mapping until the caller returns.
// Never write config after removal, an unexpected command change, or a D-state transition.
template <class Device> const char *identify(Device &d, Evidence &out,
#ifdef ORCHARD_POWER_DRAIN
                                            const PowerDrain &window,
#endif
                                            bool requireIdle = false) {
#ifdef ORCHARD_POWER_DRAIN
    const auto permitted=[&] { return window.running(); };
#else
    const auto permitted=[] { return true; };
#endif
    if (!permitted()) return "power-interrupted";
    const Config start = out.initial = d.sample();
    if (const char *why = blocked(start)) return why;
    const bool needsEnable = !(start.command & 2);
    if ((needsEnable || requireIdle) && (start.command & ~0x0400u)) return "not-quiescent";
    if (!permitted() || !d.openExclusive()) return "provider-busy";
    if (!same(start, d.sample())) return "state-changed-on-open";
    if (!permitted() || !d.mapBAR0Page()) return "BAR0-not-confirmed";
    if (!same(start, d.sample()) || !permitted()) return "state-changed-before-read";
#ifdef ORCHARD_WORD_REVIEW
    if (!needsEnable) return "not-quiescent";
    const WordChange request=d.changeDecode(start,true,window);
    if (request==WordChange::denied) return "decode-not-confirmed";
    out.changed=true;
    const bool accepted=request==WordChange::confirmed;
#else
    constexpr bool accepted=true;
    if (needsEnable) {
        if (d.memoryEnable(true)) return "decode-already-acquired-elsewhere";
        out.changed = true;
    }
#endif
    const Config enabled{true, static_cast<uint16_t>(start.command | 2), 0};
    const char *result = "decode-not-confirmed";
    if (accepted && same(enabled, d.sample()) && permitted()) {
#ifdef ORCHARD_PMU_FENCED
        if (d.safeToRead()) {
#endif
        out.boot0 = d.readBoot0();
        out.read = true;
        result = gp106(out.boot0) ? "GP106-identified" : "unexpected-hardware-id";
#ifdef ORCHARD_PMU_FENCED
        }
#endif
    }
    if (out.changed) {
#ifdef ORCHARD_PMU_FENCED
        d.beginUndo();
#endif
        const Config now = d.sample();
        if (same(enabled, now)) {
#ifdef ORCHARD_WORD_REVIEW
            if (d.changeDecode(start,false,window)!=WordChange::confirmed) return "restore-not-confirmed";
#else
            d.memoryEnable(false);
#endif
        }
        else if (!same(start, now)) return "restore-not-confirmed";
        out.restored = same(start, d.sample());
        if (!out.restored) return "restore-not-confirmed";
    }
    return permitted() ? result : "power-interrupted";
}
}
