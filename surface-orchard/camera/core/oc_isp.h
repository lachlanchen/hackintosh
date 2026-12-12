/*
 * Minimal software ISP for IPU3-packed RAW10 Bayer frames.
 * Pipeline: unpack -> black level -> white balance -> demosaic -> colour
 * matrix -> sRGB gamma -> BGRA8. Also gathers statistics for AE/AWB.
 */
#ifndef OC_ISP_H
#define OC_ISP_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

typedef enum { OC_BAYER_BGGR = 0, OC_BAYER_GBRG = 1, OC_BAYER_GRBG = 2, OC_BAYER_RGGB = 3 } oc_bayer;

typedef struct oc_isp_params {
    oc_bayer order;
    float black;        /* black level in 10-bit units */
    float wb_r, wb_g, wb_b;
    float ccm[9];       /* row-major, applied to white-balanced linear RGB */
    float digital_gain;
} oc_isp_params;

typedef struct oc_isp_stats {
    double mean_r, mean_g, mean_b; /* black-subtracted, 0..1 */
    double mean_luma;              /* centre-weighted, 0..1 */
    double clipped;                /* fraction of near-saturated samples */
    uint32_t samples;
} oc_isp_stats;

void oc_isp_defaults(oc_isp_params *p);
void oc_isp_unpack_line(const uint8_t *src, uint16_t *dst, unsigned width);
/* OV7251 VGA only, not Bayer. No streaming or sensor operations. */
enum { OCIRWidth = 640, OCIRHeight = 480, OCIRStride = 832, OCIRBytes = OCIRHeight * OCIRStride };
bool oc_isp_ov7251_bgra(const uint8_t *raw, size_t bytes,
                        uint8_t *out, size_t out_size, size_t out_stride);
/* Stats over the raw frame (sub-sampled). */
void oc_isp_stats_raw(const uint8_t *raw, unsigned bpl, unsigned w, unsigned h, const oc_isp_params *p,
                      oc_isp_stats *s);
/* Half-resolution 2x2 demosaic: output (w/2)x(h/2). */
bool oc_isp_quad_bgra(const uint8_t *raw, unsigned bpl, unsigned w, unsigned h, const oc_isp_params *p,
                      uint8_t *out, size_t out_stride);
/* Full-resolution bilinear demosaic of a crop (x0,y0,cw,ch) in sensor pixels, even offsets. */
bool oc_isp_bilinear_bgra(const uint8_t *raw, unsigned bpl, unsigned w, unsigned h, const oc_isp_params *p,
                          unsigned x0, unsigned y0, unsigned cw, unsigned ch, uint8_t *out, size_t out_stride);
/* Gray-world AWB update (smoothed). */
void oc_isp_awb(oc_isp_params *p, const oc_isp_stats *s, float smoothing);

#endif
