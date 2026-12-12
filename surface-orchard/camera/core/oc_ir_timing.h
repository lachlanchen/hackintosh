/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OC_IR_TIMING_H
#define OC_IR_TIMING_H

#include "oc_isp.h"

/* SB2 CAM3 timing model only. No register list or capture/illumination controls. */
typedef struct {
    uint32_t link_hz, pixel_hz;
    uint32_t frame_ns;
    uint16_t line_clocks, frame_lines, blank_lines, max_exposure_lines;
} oc_ir_timing;

static inline bool oc_ir_timing_for_mode(uint32_t xclk_hz, uint32_t link_hz, unsigned lanes,
                                         unsigned nominal_fps, oc_ir_timing *out)
{
    if (!out || lanes != 1 || xclk_hz != 19200000 || link_hz != 319200000)
        return false;
    unsigned lines;
    switch (nominal_fps) {
        case 30: lines = 1724; break;
        case 60: lines = 860; break;
        case 90: lines = 572; break;
        default: return false;
    }
    /* Divide before multiplying. Both PLL1 orderings give the same link
     * rate, but only this one keeps the intermediate oscillator in range. */
    const uint64_t vco = (uint64_t)(xclk_hz / 4) * 133;
    const uint32_t pixels = (xclk_hz / 4) * 50 / 5; /* array clock, PLL2 */
    const unsigned hts = 928;
    if (vco < 300000000 || vco > 800000000 || vco != 2ULL * link_hz ||
        (uint64_t)pixels * OCIRWidth * 10 > vco * hts)
        return false;
    const uint64_t ns = (1000000000ULL * hts * lines + pixels / 2) / pixels;
    *out = (oc_ir_timing){link_hz, pixels, (uint32_t)ns, hts, (uint16_t)lines,
                          (uint16_t)(lines - OCIRHeight), (uint16_t)(lines - 20)};
    return true;
}

#endif
