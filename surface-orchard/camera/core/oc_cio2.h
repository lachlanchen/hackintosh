/*
 * Intel IPU3 CIO2 (CSI-2 receiver + DMA) programming, following the Linux
 * ipu3-cio2 driver. Frames are delivered in IPU3 packed RAW10 (25 pixels per
 * 32 bytes, lines padded to 64 bytes). Completion is detected by polling the
 * frame buffer pointer table (FBPT); the device's interrupts stay disabled.
 */
#ifndef OC_CIO2_H
#define OC_CIO2_H

#include "oc_hw.h"

#define OC_CIO2_SLOTS     32u  /* CIO2_MAX_BUFFERS: FBPT ring length */
#define OC_CIO2_MAX_LOPS  8u
#define OC_CIO2_MAX_BUFS  8u
#ifdef ORCHARD_NATIVE_FIELD
enum { OCFullParts=4, OCPartPages=390, OCPartBytes=OCPartPages*4096 };
#endif

typedef struct oc_cio2_frame {
    unsigned slot;
    unsigned buf;
    uint32_t ctrl;
    uint32_t bytes;
    uint16_t frame_num;
    uint64_t t_us;
    const uint8_t *data;
} oc_cio2_frame;

typedef struct oc_cio2 {
    oc_dev *dev;
    unsigned port, lanes;
    long long link_freq;
    unsigned width, height, bpl;
    size_t frame_bytes;
    unsigned pages, lops;
    unsigned nbuf;
    oc_dma fbpt, dummy_page, dummy_lop;
    oc_dma buf[OC_CIO2_MAX_BUFS];
#ifdef ORCHARD_NATIVE_FIELD
    // For the 2560x1920 mode buf holds rows 0..479 only; the other
    // three 480-row parts have separate maps, all inside the 2 MiB limit.
    oc_dma tail[OC_CIO2_MAX_BUFS][OCFullParts-1];
    bool segmented;
    const char *live_error;
#endif
    oc_dma lop[OC_CIO2_MAX_BUFS][OC_CIO2_MAX_LOPS];
    unsigned next_slot;
    bool running;
    uint32_t frames, errors;
} oc_cio2;

static inline unsigned oc_cio2_bpl(unsigned width) { return (width + 49) / 50 * 64; }

int oc_cio2_power_up(oc_dev *d);
int oc_cio2_setup(oc_cio2 *c, oc_dev *d, unsigned port, unsigned lanes, long long link_freq,
                  unsigned width, unsigned height, unsigned nbuf);
int oc_cio2_start(oc_cio2 *c);
/* 1 = frame ready, 0 = timeout, -1 = DMA error/halt. */
int oc_cio2_wait_frame(oc_cio2 *c, oc_cio2_frame *f, unsigned timeout_ms);
#ifdef ORCHARD_VIDEO_LIVE
int oc_cio2_live(oc_cio2 *c, oc_cio2_frame *f, unsigned *warmup, unsigned timeout_ms);
#endif
/* One-shot burst: never rearm a descriptor. An empty startup slot cannot block later slots. */
int oc_cio2_wait_burst(oc_cio2 *c, oc_cio2_frame *f, unsigned timeout_ms);
#ifdef ORCHARD_VIDEO_BURST
#include "FrontVideoBurst.h"
int oc_cio2_wait_video(oc_cio2 *c, oc_cio2_frame out[OCFrontCount], unsigned timeout_ms);
#endif
void oc_cio2_requeue(oc_cio2 *c, const oc_cio2_frame *f);
void oc_cio2_stop(oc_cio2 *c);
void oc_cio2_release(oc_cio2 *c);
void oc_cio2_dump(const oc_cio2 *c, const char *when);
void oc_cio2_print_pci(oc_dev *d);

#endif
