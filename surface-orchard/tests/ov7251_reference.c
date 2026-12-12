// SPDX-License-Identifier: GPL-2.0-only
// Built only against the hash-pinned local upstream data, not linked into a driver.
#include <assert.h>
#include <stdio.h>
#include "oc_ir_timing.h"

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef int64_t s64;
struct v4l2_fract { u32 numerator, denominator; };
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#include "ov7251_tables.h"

static unsigned lookup(const struct ov7251_mode_info *m, unsigned reg) {
    unsigned value = 256;
    for (unsigned i = 0; i < m->data_size; ++i) {
        if (m->data[i].reg == reg) {
            assert(value == 256);
            value = m->data[i].val;
        }
    }
    assert(value < 256);
    return value;
}

static unsigned pair(const struct ov7251_mode_info *m, unsigned reg) {
    return (lookup(m, reg) << 8) | lookup(m, reg + 1);
}

int main(void) {
    const unsigned input = supported_xclk_rates[OV7251_19_2_MHZ];
    const struct ov7251_pll_cfgs *clock = ov7251_pll_cfgs[OV7251_19_2_MHZ];
    unsigned slot = 0;
    while (slot < ARRAY_SIZE(link_freq) && link_freq[slot] != 319200000)
        ++slot;
    assert(slot == 1 && link_freq[0] == 240000000);
    const struct ov7251_pll1_cfg *pll = clock->pll1[slot];
    const uint64_t old_vco = input / pll->pre_div * (uint64_t)pll->mult;
    const uint64_t fixed_vco = input / pll->div * (uint64_t)pll->mult;
    assert(old_vco > 800000000 && old_vco / pll->div == fixed_vco);
    assert(fixed_vco == 2 * (uint64_t)link_freq[slot] && fixed_vco / 10 == (uint64_t)pixel_rates[slot]);
    const struct ov7251_pll2_cfg *array = clock->pll2;
    assert(array->div == 0);
    const unsigned array_clock = input / array->pre_div * array->mult / array->sys_div;
    assert(array_clock == 48000000 && array_clock != pixel_rates[slot]);
    assert(ARRAY_SIZE(ov7251_mode_info_data) == 3);
    for (unsigned i = 0; i < ARRAY_SIZE(ov7251_global_init_setting); ++i)
        assert(ov7251_global_init_setting[i].reg != OV7251_SC_MODE_SELECT);
    for (unsigned i = 0; i < ARRAY_SIZE(ov7251_mode_info_data); ++i) {
        const struct ov7251_mode_info *m = &ov7251_mode_info_data[i];
        oc_ir_timing t;
        assert(oc_ir_timing_for_mode(input, link_freq[slot], 1, 30 * (i + 1), &t));
        assert(t.pixel_hz == array_clock && t.link_hz == link_freq[slot]);
        assert(pair(m, 0x3808) == m->width && m->width == OCIRWidth);
        assert(pair(m, 0x380a) == m->height && m->height == OCIRHeight);
        assert(pair(m, 0x380c) == OV7251_FIXED_PPL && t.line_clocks == OV7251_FIXED_PPL);
        assert(pair(m, OV7251_TIMING_VTS_REG) == m->vts && t.frame_lines == m->vts);
        assert(t.blank_lines == m->vts - m->height && t.max_exposure_lines == m->exposure_max);
        assert(m->exposure_def <= t.max_exposure_lines && m->exposure_max + OV7251_INTEGRATION_MARGIN == m->vts);
        double fps = (double)array_clock / (OV7251_FIXED_PPL * m->vts);
        assert((unsigned)(fps * m->timeperframe.numerator + 0.5) == m->timeperframe.denominator);
        assert(t.frame_ns == (unsigned)(1e9 / fps + 0.5));
        printf("OV7251: %ux%u, %.4f fps, %u blank lines, %u exposure limit.\n",
               m->width, m->height, fps, t.blank_lines, t.max_exposure_lines);
    }
    puts("Three mode tables checked. Rejected old clock index, PLL ordering and array rate. No I/O.");
}
