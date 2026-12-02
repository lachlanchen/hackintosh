/*
 * OmniVision OV5693 (front camera, I2C2 address 0x36, 2-lane CSI-2 on CIO2
 * port 1, 19.2 MHz XVCLK, 419.2 MHz link). Register values follow the
 * upstream Linux ov5693 driver.
 */
#ifndef OC_OV5693_H
#define OC_OV5693_H

#include "oc_i2c.h"

#define OV5693_I2C_ADDR       0x36
#define OV5693_CSI_PORT       1
#define OV5693_LANES          2
#define OV5693_LINK_FREQ      419200000ll
#define OV5693_PIXEL_RATE     167680000u
#define OV5693_PPL            2688u
#define OV5693_ACTIVE_W       2592u
#define OV5693_ACTIVE_H       1944u

typedef struct oc_ov5693_mode {
    unsigned width, height; /* output size */
    bool binning;           /* 2x2 binning of the full active area */
    unsigned vts;           /* frame length in lines */
    bool hflip, vflip;
    unsigned test_pattern;  /* 0 off, 2 colour bars */
} oc_ov5693_mode;

typedef struct oc_ov5693 {
    oc_dev *dev;
    oc_i2c i2c;
    oc_ov5693_mode mode;
    unsigned exposure;      /* lines */
    unsigned again;         /* raw AGC register 0x350A/B (0x10..0x3ff) */
    bool powered;
} oc_ov5693;

int oc_ov5693_power_on(oc_ov5693 *s, oc_dev *d);
void oc_ov5693_power_off(oc_ov5693 *s);
int oc_ov5693_detect(oc_ov5693 *s, uint16_t *chip_id);
int oc_ov5693_configure(oc_ov5693 *s, const oc_ov5693_mode *m);
int oc_ov5693_stream(oc_ov5693 *s, bool on);
int oc_ov5693_set_exposure(oc_ov5693 *s, unsigned lines, unsigned again);
unsigned oc_ov5693_max_exposure(const oc_ov5693 *s);
/* Teardown order: assert reset, stop clock, then turn the privacy LED off. */
uint32_t oc_ov5693_teardown(OCTeardownEntry *e);
void oc_ov5693_mode_default(oc_ov5693_mode *m, bool binning);

#endif
