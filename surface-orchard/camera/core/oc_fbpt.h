/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include "oc_cio2.h"

#define FBPT_CTRL_VALID              (1u << 0)
#define FBPT_CTRL_IOC                (1u << 1)
#define FBPT_CTRL_IOS                (1u << 2)
#define LOP_ENTRIES                  1024u

typedef struct __attribute__((packed)) fbpt_entry {
    union {
        struct __attribute__((packed)) {
            uint32_t ctrl;
            uint16_t cur_line_num;
            uint16_t frame_num;
            uint32_t first_page_offset;
        } first;
        struct __attribute__((packed)) {
            uint32_t timestamp;
            uint32_t num_of_bytes;
            uint16_t last_page_available_bytes;
            uint16_t num_of_pages;
        } second;
    };
    uint32_t lop_page_addr;
} fbpt_entry;

#ifdef __cplusplus
static_assert(sizeof(fbpt_entry)==16,"FBPT entry must be 16 bytes");
#else
_Static_assert(sizeof(fbpt_entry)==16,"FBPT entry must be 16 bytes");
#endif
