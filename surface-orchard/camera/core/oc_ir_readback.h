/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OC_IR_READBACK_H
#define OC_IR_READBACK_H

#include "oc_ir_timing.h"

/* Read-only OV7251 mode qualification. A read returns one byte or a negative
 * error. A matching snapshot cannot certify a visible privacy indicator
 * or prove that an emitter is electrically off. */
typedef int (*oc_ir_read_byte)(void *context, uint16_t reg);

static inline bool oc_ir_output_state(oc_ir_read_byte read_byte, void *context, bool streaming)
{
    /* SC_REG5 controls the output pads, including the strobe. Check it on
     * both sides of MODE_SELECT so an incomplete transition is not accepted. */
    return read_byte && read_byte(context, 0x3005) == 0 &&
           read_byte(context, 0x0100) == (streaming ? 1 : 0) &&
           read_byte(context, 0x3005) == 0;
}

/* These are reference mode values. Never fix a mismatch by programming
 * a pulse sequence, even when the output pad appears disabled. */
static inline bool oc_ir_passive_reference(oc_ir_read_byte read_byte, void *context)
{
    return read_byte && read_byte(context, 0x3b81) == 0xa5 &&
           read_byte(context, 0x3b8c) == 0 && read_byte(context, 0x3b8d) == 0;
}

static inline bool oc_ir_check_mode(oc_ir_read_byte read_byte, void *context, unsigned fps,
                                    unsigned exposure_lines, bool streaming)
{
    oc_ir_timing t;
    if (!read_byte || !oc_ir_timing_for_mode(19200000, 319200000, 1, fps, &t) ||
        !exposure_lines || exposure_lines > t.max_exposure_lines ||
        read_byte(context, 0x300a) != 0x77 || read_byte(context, 0x300b) != 0x50 ||
        !oc_ir_output_state(read_byte, context, streaming))
        return false;

    /* Two PLL1 setups yield the same link rate. Only the prescale-by-four
     * version keeps the intermediate oscillator in range on this board. */
    const struct { uint16_t reg; uint8_t expected; } fields[] = {
        {0x30b4, 4}, {0x30b3, 133}, {0x30b1, 1}, {0x30b0, 10}, {0x30b5, 5},
        {0x3098, 4}, {0x3099, 50}, {0x309d, 0}, {0x309a, 5}, {0x309b, 4},
        {0x3808, OCIRWidth >> 8}, {0x3809, OCIRWidth & 255},
        {0x380a, OCIRHeight >> 8}, {0x380b, OCIRHeight & 255},
        {0x380c, (uint8_t)(t.line_clocks >> 8)}, {0x380d, (uint8_t)t.line_clocks},
        {0x380e, (uint8_t)(t.frame_lines >> 8)}, {0x380f, (uint8_t)t.frame_lines},
        {0x3500, (uint8_t)(exposure_lines >> 12)}, {0x3501, (uint8_t)(exposure_lines >> 4)},
        {0x3502, (uint8_t)(exposure_lines << 4)}, {0x3503, 7},
    };
    for (unsigned i = 0; i < sizeof(fields) / sizeof(fields[0]); ++i)
        if (read_byte(context, fields[i].reg) != fields[i].expected)
            return false;
    return oc_ir_passive_reference(read_byte, context) &&
           oc_ir_output_state(read_byte, context, streaming);
}
#endif
