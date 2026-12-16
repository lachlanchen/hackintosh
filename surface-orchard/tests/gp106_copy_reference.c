// SPDX-License-Identifier: MIT
// Compare against the public class definitions. No driver or device I/O.
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "clc06f.h"
#ifdef ORCHARD_COPY_A
#include "clc0b5.h"
#define CE(name) NVC0B5_##name
#define CE_CLASS PASCAL_DMA_COPY_A
#define copy_reference copy_reference_a
#else
#include "clc1b5.h"
#define CE(name) NVC1B5_##name
#define CE_CLASS PASCAL_DMA_COPY_B
#endif

#define FIELD(range, x) (((uint32_t)(x) & (UINT32_MAX >> (31 - ((1 ? range) - (0 ? range))))) << (0 ? range))
#define MODE(field, x) FIELD(CE(LAUNCH_DMA_##field), CE(LAUNCH_DMA_##field##_##x))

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
        FIELD(NVC06F_SET_OBJECT_NVCLASS, CE_CLASS)
    };
    const uint32_t xfer[] = {
        inc(CE(SET_SEMAPHORE_A), CE(SET_SEMAPHORE_PAYLOAD)),
        FIELD(CE(SET_SEMAPHORE_A_UPPER), done >> 32),
        FIELD(CE(SET_SEMAPHORE_B_LOWER), done),
        FIELD(CE(SET_SEMAPHORE_PAYLOAD_PAYLOAD), tag),
        inc(CE(OFFSET_IN_UPPER), CE(LINE_COUNT)),
        FIELD(CE(OFFSET_IN_UPPER_UPPER), input >> 32),
        FIELD(CE(OFFSET_IN_LOWER_VALUE), input),
        FIELD(CE(OFFSET_OUT_UPPER_UPPER), output >> 32),
        FIELD(CE(OFFSET_OUT_LOWER_VALUE), output),
        FIELD(CE(PITCH_IN_VALUE), 1088),
        FIELD(CE(PITCH_OUT_VALUE), 1152),
        FIELD(CE(LINE_LENGTH_IN_VALUE), 1024),
        FIELD(CE(LINE_COUNT_VALUE), 3),
        inc(CE(LAUNCH_DMA), CE(LAUNCH_DMA)),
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
