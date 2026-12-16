/* User-space access to OrchardCamera.kext (root only). */
#ifndef OC_HW_H
#define OC_HW_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifndef ORCHARD_FIXED_FRAME
#include <IOKit/IOKitLib.h>
#endif

#include "OrchardCameraShared.h"

typedef struct oc_dev {
#ifdef ORCHARD_FIXED_FRAME
    void *pci;
    bool master, quarantine;
#ifdef ORCHARD_MAPPED_VIDEO
    void *mapping;
#endif
#else
    io_connect_t conn;
#endif
    volatile uint32_t *reg[kOCRegionCount];
    uint64_t regLen[kOCRegionCount];
    uint64_t regPhys[kOCRegionCount];
} oc_dev;

typedef struct oc_dma {
    uint32_t id;
    size_t bytes;
    uint8_t *va;
    uint64_t *pa; /* one device address per 4 KiB page */
    uint32_t pages;
    bool valid;
#ifdef ORCHARD_FIXED_FRAME
    void *memory, *command;
#endif
} oc_dma;

int oc_open(oc_dev *d);
void oc_close(oc_dev *d);

static inline uint32_t oc_rd(const oc_dev *d, unsigned r, uint32_t off)
{
    return d->reg[r][off / 4];
}

static inline void oc_wr(const oc_dev *d, unsigned r, uint32_t off, uint32_t v)
{
    d->reg[r][off / 4] = v;
}

int oc_cfg_read(oc_dev *d, uint32_t off, uint32_t width, uint32_t *val);
int oc_cfg_write(oc_dev *d, uint32_t off, uint32_t width, uint32_t val);
int oc_bus_master(oc_dev *d, bool en);
int oc_mem_enable(oc_dev *d, bool en);
int oc_dma_alloc(oc_dev *d, size_t bytes, oc_dma *out);
int oc_dma_free(oc_dev *d, oc_dma *b);
int oc_set_teardown(oc_dev *d, const OCTeardownEntry *e, uint32_t n);
int oc_stop_cio2(oc_dev *d, bool *halted);
uint64_t oc_now_us(void);
void oc_sleep_us(uint64_t us);

#endif
