// SPDX-License-Identifier: MIT
#pragma once
#if defined(ORCHARD_BOARD_AUDIT) && !defined(ORCHARD_PMU_WINDOW)
#error "The board audit needs the full PMU survey"
#endif

namespace orchard::pascal::frame {
// One call, one local record. No samples, addresses, time values or bytes.
// A failed unmap stays failed even if releasing the other slots succeeds.
struct BoardAudit {
#ifdef ORCHARD_BOARD_AUDIT
#ifdef ORCHARD_BOARD_OWNER
    const char *layout=nullptr;
#ifdef ORCHARD_BOARD_PROOF
    unsigned evidence=0;
#ifdef ORCHARD_BOARD_TRAILER
    unsigned trailerInit=0, trailerCombined=0, trailerPower=0;
#ifdef ORCHARD_BOARD_SHAPE
    unsigned shape=0, bankProduct=0, geometry=0;
    unsigned infoDevice=0;
    unsigned char fingerprint[32]{};
#ifdef ORCHARD_BOARD_CAPTURE
    bool matched=false;
#endif
#endif
#endif
#endif
#endif
    const char *phase="not-entered";
    const char *fault=nullptr;
    bool drops=true;
    bool closed=false,restored=false,released=false;

    void step(const char *name) { if (!fault) phase=name; }
    bool fail(const char *name) {
        if (!fault) fault=name;
        return false;
    }
    bool drop(bool ok) {
        if (ok) return true;
        drops=false;
        return fail("unmap");
    }
    const char *cleanup() const {
        if (!closed) return "not-observed";
        if (!drops) return "mapping-unconfirmed";
        if (!restored) return "pci-unconfirmed";
        if (!released) return "owner-unconfirmed";
        return "postconditions-observed";
    }
#else
    static void step(const char *) {}
    static bool fail(const char *) { return false; }
    static bool drop(bool ok) { return ok; }
#endif
};
}
