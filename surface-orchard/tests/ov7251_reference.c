// SPDX-License-Identifier: GPL-2.0-only
// Built only against the hash-pinned local upstream data, not linked into a driver.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "oc_ir_readback.h"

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

struct trial {
    const struct ov7251_mode_info *mode;
    const struct ov7251_pll1_cfg *link;
    const struct ov7251_pll2_cfg *array;
    unsigned exposure, streaming, calls, bad_at, flip;
    bool old_pll;
};

static int read_byte(void *context, uint16_t address) {
    struct trial *s = context;
    unsigned value;
    switch (address) {
    case OV7251_CHIP_ID_HIGH: value = OV7251_CHIP_ID_HIGH_BYTE; break;
    case OV7251_CHIP_ID_LOW: value = OV7251_CHIP_ID_LOW_BYTE; break;
    case OV7251_SC_MODE_SELECT: value = s->streaming; break;
    case OV7251_PLL1_PRE_DIV_REG: value = s->old_pll ? s->link->pre_div : s->link->div; break;
    case OV7251_PLL1_DIVIDER_REG: value = s->old_pll ? s->link->div : s->link->pre_div; break;
    case OV7251_PLL1_MULT_REG: value = s->link->mult; break;
    case OV7251_PLL1_PIX_DIV_REG: value = s->link->pix_div; break;
    case OV7251_PLL1_MIPI_DIV_REG: value = s->link->mipi_div; break;
    case OV7251_PLL2_PRE_DIV_REG: value = s->array->pre_div; break;
    case OV7251_PLL2_MULT_REG: value = s->array->mult; break;
    case OV7251_PLL2_DIVIDER_REG: value = s->array->div; break;
    case OV7251_PLL2_SYS_DIV_REG: value = s->array->sys_div; break;
    case OV7251_PLL2_ADC_DIV_REG: value = s->array->adc_div; break;
    case OV7251_AEC_EXPO_0: value = (s->exposure & 0xf000) >> 12; break;
    case OV7251_AEC_EXPO_1: value = (s->exposure & 0x0ff0) >> 4; break;
    case OV7251_AEC_EXPO_2: value = (s->exposure & 0x000f) << 4; break;
    default: value = lookup(s->mode, address); break;
    }
    if (++s->calls == s->bad_at)
        return s->flip ? (int)(value ^ s->flip) : -1;
    return (int)value;
}

static unsigned exercise(struct trial s, unsigned fps) {
    unsigned injected = 0;
    assert(!oc_ir_check_mode(NULL, &s, fps, 1, false));
    assert(!oc_ir_check_mode(read_byte, &s, 24, 1, false));
    assert(!oc_ir_check_mode(read_byte, &s, fps, 0, false));
    assert(!oc_ir_check_mode(read_byte, &s, fps, s.mode->exposure_max + 1, false));
    assert(!s.calls);
    const unsigned exposures[] = {1, s.mode->exposure_def, s.mode->exposure_max};
    for (unsigned e = 0; e < ARRAY_SIZE(exposures); ++e) {
        s.exposure = exposures[e];
        for (s.streaming = 0; s.streaming < 2; ++s.streaming) {
            s.calls = s.bad_at = 0;
            assert(oc_ir_check_mode(read_byte, &s, fps, s.exposure, s.streaming));
            const unsigned count = s.calls;
            assert(count == 33);
            assert(!oc_ir_check_mode(read_byte, &s, fps, s.exposure, !s.streaming));
            s.old_pll = true;
            assert(!oc_ir_check_mode(read_byte, &s, fps, s.exposure, s.streaming));
            s.old_pll = false;
            for (s.bad_at = 1; s.bad_at <= count; ++s.bad_at) {
                for (unsigned b = 0; b <= 8; ++b) {
                    s.flip = b ? 1u << (b - 1) : 0;
                    s.calls = 0;
                    assert(!oc_ir_check_mode(read_byte, &s, fps, s.exposure, s.streaming));
                    assert(s.calls == s.bad_at);
                    ++injected;
                }
            }
        }
    }
    return injected;
}

int main(int argc, char **argv) {
    if (argc==2 && !strcmp(argv[1],"--standby-data")) {
        const struct ov7251_mode_info *vga=&ov7251_mode_info_data[0];
        assert(vga->data==ov7251_setting_vga_30fps && vga->exposure_def==504);
        for (unsigned i=0;i<vga->data_size;++i) {
            const struct reg_value *r=&vga->data[i];
            // No strobe settings, streaming or pad control in the generated data.
            if ((r->reg>>8)==0x3b || !i) continue;
            assert(r->reg>=0x3012 && r->reg<=0x5001 && r->reg>>8!=0x3d);
            const uint8_t bytes[]={(uint8_t)(r->reg>>8),(uint8_t)r->reg,r->val};
            if (fwrite(bytes,1,3,stdout)!=3) return 1;
        }
        return fflush(stdout)!=0;
    }
    assert(argc==1);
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
    unsigned rejected = 0;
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
        assert(m->data[0].reg == 0x3005 && m->data[0].val == 0);
        for (unsigned j = 0; j < m->data_size; ++j)
            assert(m->data[j].reg != OV7251_SC_MODE_SELECT);
        rejected += exercise((struct trial){.mode=m, .link=pll, .array=array}, 30 * (i + 1));
        printf("OV7251: %ux%u, %.4f fps, %u blank lines, %u exposure limit.\n",
               m->width, m->height, fps, t.blank_lines, t.max_exposure_lines);
    }
    printf("Three mode tables checked. Rejected old clocks and %u readback faults. No I/O.\n", rejected);
}
