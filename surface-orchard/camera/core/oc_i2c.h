/*
 * Transfer through the camera nub on VoodooSerial's command gate.
 */
#ifndef OC_I2C_H
#define OC_I2C_H

#include "oc_hw.h"

typedef struct oc_i2c {
    oc_dev *dev;
} oc_i2c;

int oc_i2c_init(oc_i2c *bus, oc_dev *d, unsigned region, uint8_t addr);
void oc_i2c_print(const oc_i2c *bus);

/* 16-bit register address, 8-bit data (OmniVision CCI). */
int oc_cci_write8(oc_i2c *bus, uint16_t reg, uint8_t val);
int oc_cci_read(oc_i2c *bus, uint16_t reg, unsigned bytes, uint32_t *val);
int oc_cci_write(oc_i2c *bus, uint16_t reg, unsigned bytes, uint32_t val);

#endif
