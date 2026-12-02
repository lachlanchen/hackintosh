#include "oc_ov5693.h"
#include "oc_gpio.h"

#include <stdio.h>

#include "OrchardOV5693Table.h"

#define REG_STREAM      0x0100
#define REG_SW_RESET    0x0103
#define REG_CHIP_ID     0x300a
#define REG_EXPOSURE    0x3500 /* 24-bit, lines << 4 */
#define REG_AGAIN       0x350a /* 16-bit, code << 4 */
#define REG_MWB_R       0x3400
#define REG_MWB_G       0x3402
#define REG_MWB_B       0x3404
#define REG_CROP_X0     0x3800
#define REG_CROP_Y0     0x3802
#define REG_CROP_X1     0x3804
#define REG_CROP_Y1     0x3806
#define REG_OUT_W       0x3808
#define REG_OUT_H       0x380a
#define REG_HTS         0x380c
#define REG_VTS         0x380e
#define REG_OFF_X       0x3810
#define REG_OFF_Y       0x3812
#define REG_INC_X       0x3814
#define REG_INC_Y       0x3815
#define REG_FORMAT1     0x3820
#define REG_FORMAT2     0x3821
#define REG_TEST        0x5e00
#define REG_GROUP_HOLD  0x3208

void oc_ov5693_mode_default(oc_ov5693_mode *m, bool binning)
{
    m->binning = binning;
    m->width = binning ? OV5693_ACTIVE_W / 2 : OV5693_ACTIVE_W;
    m->height = binning ? OV5693_ACTIVE_H / 2 : OV5693_ACTIVE_H;
    /* 30 fps: pixel_rate / PPL / 30, aligned down to 2 lines (2078). */
    m->vts = (OV5693_PIXEL_RATE / OV5693_PPL / 30) & ~1u;
    /* The module is mounted upside down (SSDB degree = 1): flip both axes. */
    m->hflip = true;
    m->vflip = true;
    m->test_pattern = 0;
}

uint32_t oc_ov5693_teardown(OCTeardownEntry *e)
{
    const oc_pad *pads[3] = { &OC_PAD_RESET, &OC_PAD_CLK_EN, &OC_PAD_LED };
    for (unsigned i = 0; i < 3; i++) {
        e[i].region = pads[i]->region;
        e[i].offset = pads[i]->padcfg;
        e[i].mask = OC_PADCFG0_TXSTATE;
        e[i].value = 0;
        e[i].delayUs = i == 0 ? 1000 : 0;
    }
    return 3;
}

int oc_ov5693_power_on(oc_ov5693 *s, oc_dev *d)
{
    s->dev = d;
    if (oc_i2c_init(&s->i2c, d, kOCRegionI2C2, OV5693_I2C_ADDR))
        return -1;
    OCTeardownEntry td[4];
    uint32_t n = oc_ov5693_teardown(td);
    if (oc_set_teardown(d, td, n)) {
        fprintf(stderr, "ov5693: could not register teardown\n");
        return -1;
    }

    /* Privacy LED first so the camera is never on without the light. */
    if (oc_pad_output(d, &OC_PAD_LED, 1))
        return -1;
    if (oc_pad_output(d, &OC_PAD_RESET, 0) || oc_pad_output(d, &OC_PAD_CLK_EN, 1)) {
        oc_ov5693_power_off(s);
        return -1;
    }
    oc_sleep_us(2000);
    if (oc_pad_output(d, &OC_PAD_RESET, 1)) {
        oc_ov5693_power_off(s);
        return -1;
    }
    oc_sleep_us(10000);
    s->powered = true;
    return 0;
}

void oc_ov5693_power_off(oc_ov5693 *s)
{
    if (!s->dev)
        return;
    oc_pad_output(s->dev, &OC_PAD_RESET, 0);
    oc_sleep_us(1000);
    oc_pad_output(s->dev, &OC_PAD_CLK_EN, 0);
    oc_pad_output(s->dev, &OC_PAD_LED, 0);
    s->powered = false;
}

int oc_ov5693_detect(oc_ov5693 *s, uint16_t *chip_id)
{
    uint32_t id = 0;
    if (oc_cci_read(&s->i2c, REG_CHIP_ID, 2, &id))
        return -1;
    *chip_id = (uint16_t)id;
    return id == 0x5690 ? 0 : -1;
}

static int write_list(oc_ov5693 *s, const reg8 *list, unsigned n)
{
    for (unsigned i = 0; i < n; i++) {
        if (oc_cci_write8(&s->i2c, list[i].reg, list[i].val)) {
            fprintf(stderr, "ov5693: write %04x failed\n", list[i].reg);
            return -1;
        }
    }
    return 0;
}

int oc_ov5693_configure(oc_ov5693 *s, const oc_ov5693_mode *m)
{
    int e = 0;
    e |= oc_cci_write8(&s->i2c, REG_SW_RESET, 0x01);
    oc_sleep_us(5000);
    if (e || write_list(s, global_regs, sizeof(global_regs) / sizeof(global_regs[0])))
        return -1;

    const unsigned left = 16, top = 6; /* active area start */
    e |= oc_cci_write(&s->i2c, REG_CROP_X0, 2, left);
    e |= oc_cci_write(&s->i2c, REG_OFF_X, 2, 0);
    e |= oc_cci_write(&s->i2c, REG_OUT_W, 2, m->width);
    e |= oc_cci_write(&s->i2c, REG_CROP_X1, 2, left + OV5693_ACTIVE_W);
    e |= oc_cci_write(&s->i2c, REG_HTS, 2, OV5693_PPL);
    e |= oc_cci_write(&s->i2c, REG_CROP_Y0, 2, top);
    e |= oc_cci_write(&s->i2c, REG_OFF_Y, 2, 0);
    e |= oc_cci_write(&s->i2c, REG_OUT_H, 2, m->height);
    e |= oc_cci_write(&s->i2c, REG_CROP_Y1, 2, top + OV5693_ACTIVE_H);
    e |= oc_cci_write8(&s->i2c, REG_INC_X, (uint8_t)(((m->binning ? 3 : 1) << 4) | 1));
    e |= oc_cci_write8(&s->i2c, REG_INC_Y, (uint8_t)(((m->binning ? 3 : 1) << 4) | 1));
    /* FORMAT1: bit0 vbin, bits 1+6 vflip. FORMAT2: bit0 hbin, bits 1+2 hflip, 0x18 from global regs. */
    e |= oc_cci_write8(&s->i2c, REG_FORMAT1, (uint8_t)((m->binning ? 0x01 : 0) | (m->vflip ? 0x42 : 0)));
    e |= oc_cci_write8(&s->i2c, REG_FORMAT2, (uint8_t)(0x18 | (m->binning ? 0x01 : 0) | (m->hflip ? 0x06 : 0)));
    e |= oc_cci_write(&s->i2c, REG_VTS, 2, m->vts);
    e |= oc_cci_write(&s->i2c, REG_MWB_R, 2, 1024);
    e |= oc_cci_write(&s->i2c, REG_MWB_G, 2, 1024);
    e |= oc_cci_write(&s->i2c, REG_MWB_B, 2, 1024);
    e |= oc_cci_write8(&s->i2c, REG_TEST, m->test_pattern == 2 ? 0x80 : 0x00);
    e |= oc_cci_write8(&s->i2c, REG_STREAM, 0x00);
    if (e)
        return -1;
    s->mode = *m;
    return oc_ov5693_set_exposure(s, m->vts / 2, 0x80);
}

unsigned oc_ov5693_max_exposure(const oc_ov5693 *s)
{
    return s->mode.vts - 8;
}

int oc_ov5693_set_exposure(oc_ov5693 *s, unsigned lines, unsigned again)
{
    unsigned maxe = oc_ov5693_max_exposure(s);
    if (lines < 1)
        lines = 1;
    if (lines > maxe)
        lines = maxe;
    /* again is the raw AGC register (0x350A/B); keep within the documented 10-bit range. */
    if (again < 0x10)
        again = 0x10;
    if (again > 0x3ff)
        again = 0x3ff;
    int e = 0;
    /* Group hold so exposure and gain change on the same frame. */
    e |= oc_cci_write8(&s->i2c, REG_GROUP_HOLD, 0x00);
    e |= oc_cci_write(&s->i2c, REG_EXPOSURE, 3, (lines << 4) & 0xffff0);
    e |= oc_cci_write(&s->i2c, REG_AGAIN, 2, again & 0x3ff);
    e |= oc_cci_write8(&s->i2c, REG_GROUP_HOLD, 0x10);
    e |= oc_cci_write8(&s->i2c, REG_GROUP_HOLD, 0xa0);
    if (!e) {
        s->exposure = lines;
        s->again = again;
    }
    return e ? -1 : 0;
}

int oc_ov5693_stream(oc_ov5693 *s, bool on)
{
    return oc_cci_write8(&s->i2c, REG_STREAM, on ? 0x01 : 0x00);
}
