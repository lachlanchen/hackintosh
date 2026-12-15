// SPDX-License-Identifier: MIT
// Compare against the public class definitions. No driver or device I/O.
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "clc06f.h"
#include "clc1b5.h"

#define FIELD(range, x) (((uint32_t)(x) & (UINT32_MAX >> (31 - ((1 ? range) - (0 ? range))))) << (0 ? range))
#define MODE(field, x) FIELD(NVC1B5_LAUNCH_DMA_##field, NVC1B5_LAUNCH_DMA_##field##_##x)

static uint32_t inc(unsigned first, unsigned last) {
    return FIELD(NVC06F_DMA_INCR_OPCODE, NVC06F_DMA_INCR_OPCODE_VALUE) |
           FIELD(NVC06F_DMA_INCR_SUBCHANNEL, 4) |
           FIELD(NVC06F_DMA_INCR_COUNT, (last-first)/4 + 1) |
           FIELD(NVC06F_DMA_INCR_ADDRESS, first/4);
}

static void entry(uint32_t *out, uint64_t va, unsigned count) {
    out[0] = FIELD(NVC06F_GP_ENTRY0_GET, va >> 2);
    out[1] = FIELD(NVC06F_GP_ENTRY1_GET_HI, va >> 32) |
             FIELD(NVC06F_GP_ENTRY1_LENGTH, count) |
             FIELD(NVC06F_GP_ENTRY1_PRIV, NVC06F_GP_ENTRY1_PRIV_USER);
}

bool copy_reference(const uint8_t *image, uint32_t tag) {
    uint32_t page[1024] = {0};
    const uint64_t va = 0x6123407000ull;
    const uint64_t input = 0x6123401080ull, output = 0x6123403100ull, done = 0x6123405080ull;
    const unsigned start = 256*NVC06F_GP_ENTRY__SIZE;
    const uint32_t bind[] = {
        inc(NVC06F_SET_OBJECT, NVC06F_SET_OBJECT),
        FIELD(NVC06F_SET_OBJECT_NVCLASS, PASCAL_DMA_COPY_B)
    };
    const uint32_t xfer[] = {
        inc(NVC1B5_SET_SEMAPHORE_A, NVC1B5_SET_SEMAPHORE_PAYLOAD),
        FIELD(NVC1B5_SET_SEMAPHORE_A_UPPER, done >> 32),
        FIELD(NVC1B5_SET_SEMAPHORE_B_LOWER, done),
        FIELD(NVC1B5_SET_SEMAPHORE_PAYLOAD_PAYLOAD, tag),
        inc(NVC1B5_OFFSET_IN_UPPER, NVC1B5_LINE_COUNT),
        FIELD(NVC1B5_OFFSET_IN_UPPER_UPPER, input >> 32),
        FIELD(NVC1B5_OFFSET_IN_LOWER_VALUE, input),
        FIELD(NVC1B5_OFFSET_OUT_UPPER_UPPER, output >> 32),
        FIELD(NVC1B5_OFFSET_OUT_LOWER_VALUE, output),
        FIELD(NVC1B5_PITCH_IN_VALUE, 1088),
        FIELD(NVC1B5_PITCH_OUT_VALUE, 1152),
        FIELD(NVC1B5_LINE_LENGTH_IN_VALUE, 1024),
        FIELD(NVC1B5_LINE_COUNT_VALUE, 3),
        inc(NVC1B5_LAUNCH_DMA, NVC1B5_LAUNCH_DMA),
        MODE(DATA_TRANSFER_TYPE, NON_PIPELINED) | MODE(FLUSH_ENABLE, TRUE) |
        MODE(SEMAPHORE_TYPE, RELEASE_ONE_WORD_SEMAPHORE) |
        MODE(SRC_MEMORY_LAYOUT, PITCH) | MODE(DST_MEMORY_LAYOUT, PITCH) |
        MODE(MULTI_LINE_ENABLE, TRUE)
    };
    entry(page, va+start, sizeof(bind)/4);
    entry(page+2, va+start+sizeof(bind), sizeof(xfer)/4);
    memcpy(page+start/4, bind, sizeof(bind));
    memcpy(page+(start+sizeof(bind))/4, xfer, sizeof(xfer));
    return memcmp(page, image, sizeof(page)) == 0;
}
