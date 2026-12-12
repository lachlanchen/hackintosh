// SPDX-License-Identifier: GPL-2.0-or-later
// Host-only recorder. No file, I2C or camera access. The generated inputs
// come from one hash-checked version of the upstream OV8865 driver.
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef int64_t s64;
#define BIT(n) (1u << (n))
#define GENMASK(hi, lo) ((BIT((hi) + 1) - 1u) & ~(BIT(lo) - 1u))
#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
#define MEDIA_BUS_FMT_SBGGR10_1X10 1
#define msleep(n) abort()

#include "definitions.h"
struct v4l2_mbus_config_mipi_csi2 { unsigned num_data_lanes; };
struct ov8865_sensor {
    unsigned long extclk_rate;
    const struct ov8865_pll_configs *pll_configs;
    struct { struct { struct v4l2_mbus_config_mipi_csi2 mipi_csi2; } bus; } endpoint;
    struct ov8865_state state;
};
#include "modes.h"

static int ov8865_update_bits(struct ov8865_sensor *s, u16 addr, u8 mask, u8 bits)
{
    if (!mask || (bits & ~mask)) return -EINVAL;
    return printf("%04x %02x %02x\n", addr, mask, bits) > 0 ? 0 : -EIO;
}
static int ov8865_write(struct ov8865_sensor *s, u16 addr, u8 bits)
{
    return ov8865_update_bits(s, addr, 255, bits);
}
#include "configure.h"

int main(void)
{
    struct ov8865_sensor dev = {
        .extclk_rate = 19200000,
        .pll_configs = &ov8865_pll_configs_19_2mhz,
        .endpoint.bus.mipi_csi2.num_data_lanes = 4
    };
    for (unsigned i = 0; i < ARRAY_SIZE(ov8865_modes); ++i) {
        const struct ov8865_mode *m = &ov8865_modes[i];
        if (m->output_size_x != 800 || m->output_size_y != 600) continue;
        if (dev.state.mode || m->hts != 1250 || m->vts != 640 ||
            ov8865_mode_mipi_clk_rate(&dev, m) != 360000000) return 1;
        dev.state.mode = m;
    }
    if (!dev.state.mode) return 1;
    return ov8865_write_sequence(&dev, ov8865_init_sequence, ARRAY_SIZE(ov8865_init_sequence)) ||
        ov8865_charge_pump_configure(&dev) || ov8865_mipi_configure(&dev) ||
        ov8865_isp_configure(&dev) || ov8865_black_level_configure(&dev) ||
        ov8865_mode_configure(&dev, dev.state.mode, MEDIA_BUS_FMT_SBGGR10_1X10) ||
        ov8865_exposure_configure(&dev, 32) || ov8865_analog_gain_configure(&dev, 128) ||
        ov8865_red_balance_configure(&dev, 1024) || ov8865_blue_balance_configure(&dev, 1024) ||
        ov8865_flip_horz_configure(&dev, false) || ov8865_flip_vert_configure(&dev, false) ||
        ov8865_test_pattern_configure(&dev, 2);
}
