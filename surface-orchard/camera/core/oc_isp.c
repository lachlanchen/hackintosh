#include "oc_isp.h"

#include <math.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

static uint8_t g_gamma[4096];
static pthread_once_t gamma_once = PTHREAD_ONCE_INIT;

static void gamma_init(void)
{
    for (int i = 0; i < 4096; i++) {
        double x = i / 4095.0, y;
        y = x <= 0.0031308 ? 12.92 * x : 1.055 * pow(x, 1.0 / 2.4) - 0.055;
        int v = (int)lround(y * 255.0);
        g_gamma[i] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
    }
}

void oc_isp_defaults(oc_isp_params *p)
{
    memset(p, 0, sizeof(*p));
    p->order = OC_BAYER_BGGR;
    p->black = 64.0f;
    p->wb_r = 1.6f;
    p->wb_g = 1.0f;
    p->wb_b = 1.6f;
    p->digital_gain = 1.0f;
    /* Mild generic CMOS correction; rows sum to 1 so grey stays grey. */
    const float ccm[9] = { 1.55f, -0.40f, -0.15f,
                           -0.25f, 1.45f, -0.20f,
                           -0.05f, -0.50f, 1.55f };
    memcpy(p->ccm, ccm, sizeof(ccm));
    pthread_once(&gamma_once, gamma_init);
}

/* 25 pixels of 10 bits in each 32-byte block, little-endian, 6 pad bits. */
void oc_isp_unpack_line(const uint8_t *src, uint16_t *dst, unsigned width)
{
    for (; width >= 25; width -= 25, src += 32, dst += 25) {
        // Six byte-aligned groups of four sites, then one site and six pad bits.
        for (unsigned i = 0; i < 6; ++i) {
            const uint8_t *s = src + 5*i;
            uint32_t word;
            memcpy(&word,s,sizeof(word));
            dst[4*i]   = word & 1023;
            dst[4*i+1] = (word >> 10) & 1023;
            dst[4*i+2] = (word >> 20) & 1023;
            dst[4*i+3] = (word >> 30) | (s[4] << 2);
        }
        dst[24] = src[30] | ((src[31] & 3) << 8);
    }
    for (unsigned i = 0; i < width; ++i) {
        const unsigned bit = 10*i, offset = bit/8;
        const unsigned pair = src[offset] | (src[offset+1] << 8);
        dst[i] = (pair >> (bit%8)) & 1023;
    }
}

/* Y10 uses one luminance per pixel. Preserve native row order and map
 * the full range linearly until an optical black level has been measured. */
bool oc_isp_ov7251_bgra(const uint8_t *raw, size_t bytes,
                        uint8_t *out, size_t out_size, size_t stride)
{
    if (!raw || !out || bytes != OCIRBytes || stride < OCIRWidth * 4 ||
        stride > out_size / OCIRHeight) return false;
    const uintptr_t src = (uintptr_t)raw, dst = (uintptr_t)out;
    if (bytes > UINTPTR_MAX - src || stride * OCIRHeight > UINTPTR_MAX - dst) return false;
    if (dst >= src ? dst - src < bytes : src - dst < stride * OCIRHeight) return false;
    uint16_t line[OCIRWidth];
    for (unsigned y = 0; y < OCIRHeight; ++y) {
        oc_isp_unpack_line(raw + y * OCIRStride, line, OCIRWidth);
        uint8_t *pixel = out + y * stride;
        for (unsigned x = 0; x < OCIRWidth; ++x, pixel += 4) {
            const uint8_t level = (uint8_t)((line[x] * 255u + 511u) / 1023u);
            pixel[0] = pixel[1] = pixel[2] = level;
            pixel[3] = 255;
        }
    }
    return true;
}

/* Position of each colour within a 2x2 cell: index = (y&1)*2 + (x&1). */
static void bayer_layout(oc_bayer o, int *ri, int *bi)
{
    switch (o) {
    case OC_BAYER_BGGR: *bi = 0; *ri = 3; break;
    case OC_BAYER_GBRG: *bi = 1; *ri = 2; break;
    case OC_BAYER_GRBG: *ri = 1; *bi = 2; break;
    default:            *ri = 0; *bi = 3; break;
    }
}

void oc_isp_stats_raw(const uint8_t *raw, unsigned bpl, unsigned w, unsigned h, const oc_isp_params *p,
                      oc_isp_stats *s)
{
    if (!s) return;
    memset(s, 0, sizeof(*s));
    if (!raw || !p || w < 2 || h < 2 || w > 2592 || h > 1944 ||
        bpl < (w+24)/25*32 || !(p->black >= 0 && p->black < 1023)) return;
    int ri, bi;
    bayer_layout(p->order, &ri, &bi);
    uint16_t *l0 = malloc(sizeof(uint16_t) * (w + 32)), *l1 = malloc(sizeof(uint16_t) * (w + 32));
    if (!l0 || !l1) { free(l0); free(l1); return; }
    double sr = 0, sg = 0, sb = 0, sl = 0, wl = 0;
    uint32_t n = 0, clip = 0;
    const float range = 1023.0f - p->black;
    for (unsigned y = 0; y + 1 < h; y += 16) {
        oc_isp_unpack_line(raw + (size_t)y * bpl, l0, w);
        oc_isp_unpack_line(raw + (size_t)(y + 1) * bpl, l1, w);
        for (unsigned x = 0; x + 1 < w; x += 16) {
            uint16_t c[4] = { l0[x], l0[x + 1], l1[x], l1[x + 1] };
            float r = (c[ri] - p->black) / range, b = (c[bi] - p->black) / range;
            float g = ((c[ri ^ 1] + c[bi ^ 1]) * 0.5f - p->black) / range;
            if (c[0] > 1000 || c[1] > 1000 || c[2] > 1000 || c[3] > 1000)
                clip++;
            sr += r;
            sg += g;
            sb += b;
            float dx = (float)x / w - 0.5f, dy = (float)y / h - 0.5f;
            float wt = 1.0f - 1.2f * (dx * dx + dy * dy); /* centre weighted */
            if (wt < 0.2f)
                wt = 0.2f;
            sl += wt * (0.25f * r * p->wb_r + 0.5f * g + 0.25f * b * p->wb_b);
            wl += wt;
            n++;
        }
    }
    free(l0);
    free(l1);
    s->samples = n;
    s->mean_r = n ? sr / n : 0;
    s->mean_g = n ? sg / n : 0;
    s->mean_b = n ? sb / n : 0;
    s->mean_luma = wl > 0 ? sl / wl : 0;
    s->clipped = n ? (double)clip / n : 0;
}

void oc_isp_awb(oc_isp_params *p, const oc_isp_stats *s, float k)
{
    if (s->mean_g < 0.01 || s->mean_r < 0.002 || s->mean_b < 0.002)
        return;
    float tr = (float)(s->mean_g / s->mean_r), tb = (float)(s->mean_g / s->mean_b);
    if (tr < 0.5f) tr = 0.5f;
    if (tr > 4.0f) tr = 4.0f;
    if (tb < 0.5f) tb = 0.5f;
    if (tb > 4.0f) tb = 4.0f;
    p->wb_r += k * (tr - p->wb_r);
    p->wb_b += k * (tb - p->wb_b);
}

static inline void emit(const oc_isp_params *p, float r, float g, float b, uint8_t *o)
{
    float dg = p->digital_gain;
    r *= p->wb_r * dg;
    g *= p->wb_g * dg;
    b *= p->wb_b * dg;
    const float *m = p->ccm;
    float R = m[0] * r + m[1] * g + m[2] * b;
    float G = m[3] * r + m[4] * g + m[5] * b;
    float B = m[6] * r + m[7] * g + m[8] * b;
    int ir = (int)(R * 4095.0f), ig = (int)(G * 4095.0f), ib = (int)(B * 4095.0f);
    ir = ir < 0 ? 0 : ir > 4095 ? 4095 : ir;
    ig = ig < 0 ? 0 : ig > 4095 ? 4095 : ig;
    ib = ib < 0 ? 0 : ib > 4095 ? 4095 : ib;
    o[0] = g_gamma[ib];
    o[1] = g_gamma[ig];
    o[2] = g_gamma[ir];
    o[3] = 255;
}

bool oc_isp_quad_bgra(const uint8_t *raw, unsigned bpl, unsigned w, unsigned h, const oc_isp_params *p,
                      uint8_t *out, size_t stride)
{
    int ri, bi;
    if (!raw || !out || !p || w<2 || w>2592 || h<2 || h>1944 || (w&1) || (h&1) ||
        bpl < (w+24)/25*32 || stride < (size_t)w*2) return false;
    bayer_layout(p->order, &ri, &bi);
    uint16_t *l0 = malloc(sizeof(uint16_t) * (w + 32)), *l1 = malloc(sizeof(uint16_t) * (w + 32));
    if (!l0 || !l1) { free(l0); free(l1); return false; }
    const float inv = 1.0f / (1023.0f - p->black), blk = p->black;
    for (unsigned y = 0; y + 1 < h; y += 2) {
        oc_isp_unpack_line(raw + (size_t)y * bpl, l0, w);
        oc_isp_unpack_line(raw + (size_t)(y + 1) * bpl, l1, w);
        uint8_t *o = out + (size_t)(y / 2) * stride;
        for (unsigned x = 0; x + 1 < w; x += 2, o += 4) {
            float c[4] = { l0[x], l0[x + 1], l1[x], l1[x + 1] };
            float r = (c[ri] - blk) * inv, b = (c[bi] - blk) * inv;
            float g = ((c[ri ^ 1] + c[bi ^ 1]) * 0.5f - blk) * inv;
            emit(p, r, g, b, o);
        }
    }
    free(l0);
    free(l1);
    return true;
}

#if defined(__clang__) && defined(__SSE2__)
typedef float sites4 __attribute__((ext_vector_type(4)));
typedef int index4 __attribute__((ext_vector_type(4)));

static inline sites4 load_sites(const uint16_t *line)
{
    typedef uint16_t raw4 __attribute__((ext_vector_type(4)));
    raw4 v;
    memcpy(&v,line,sizeof(v));
    return __builtin_convertvector(v,sites4);
}

static inline sites4 interleave(sites4 colour, sites4 green, bool green_first)
{
    return green_first ? __builtin_shufflevector(green,colour,0,5,2,7)
                       : __builtin_shufflevector(colour,green,0,5,2,7);
}

static inline index4 gamma_indices(sites4 linear)
{
    index4 raw=__builtin_convertvector(linear*4095.0f,index4);
    return __builtin_elementwise_min(__builtin_elementwise_max(raw,(index4)0),(index4)4095);
}

// Four interior sites alternate between green and the same row colour.
// Keep the scalar sequence of operations, including truncation before gamma.
static inline void four_pixels(const uint16_t *u, const uint16_t *c, const uint16_t *d,
                               int idx, int ri, int bi, float inv, const oc_isp_params *p, uint8_t *o)
{
    const bool green_first=idx!=ri && idx!=bi;
    const bool red_row=(idx>>1)==(ri>>1);
    const sites4 mid=load_sites(c);
    const sites4 horizontal=(load_sites(c-1)+load_sites(c+1))*0.5f;
    const sites4 vertical=(load_sites(u)+load_sites(d))*0.5f;
    const sites4 cross=(horizontal+vertical)*0.5f;
    const sites4 diag=(load_sites(u-1)+load_sites(u+1)+load_sites(d-1)+load_sites(d+1))*0.25f;
    const sites4 row=interleave(mid,horizontal,green_first);
    const sites4 other=interleave(diag,vertical,green_first);
    sites4 r=(((red_row ? row : other)-p->black)*inv)*(p->wb_r*p->digital_gain);
    sites4 g=((interleave(cross,mid,green_first)-p->black)*inv)*(p->wb_g*p->digital_gain);
    sites4 b=(((red_row ? other : row)-p->black)*inv)*(p->wb_b*p->digital_gain);
    const float *m=p->ccm;
    index4 ir=gamma_indices(m[0]*r+m[1]*g+m[2]*b);
    index4 ig=gamma_indices(m[3]*r+m[4]*g+m[5]*b);
    index4 ib=gamma_indices(m[6]*r+m[7]*g+m[8]*b);
    for (unsigned i=0;i<4;++i) {
        o[4*i]=g_gamma[ib[i]];
        o[4*i+1]=g_gamma[ig[i]];
        o[4*i+2]=g_gamma[ir[i]];
        o[4*i+3]=255;
    }
}
#endif

static bool bilinear(const uint8_t *raw, unsigned bpl, unsigned w, unsigned h, const oc_isp_params *p,
                     unsigned x0, unsigned y0, unsigned cw, unsigned ch, uint8_t *out, size_t stride,
                     bool batch)
{
    (void)batch;
    int ri, bi;
    if (!raw || !out || !p || w<2 || h<2 || w>2592 || h>1944 ||
        bpl<(w+24)/25*32 || !cw || !ch || x0>=w || y0>=h ||
        cw>w-x0 || ch>h-y0 || stride<(size_t)cw*4) return false;
    bayer_layout(p->order, &ri, &bi);
    uint16_t *lines = malloc(sizeof(uint16_t)*w*3);
    if (!lines) return false;
    uint16_t *ln[3]={lines,lines+w,lines+2*w};
    const float inv = 1.0f / (1023.0f - p->black), blk = p->black;
    // Reflect at the boundary to keep the Bayer phase without trimming the image.
    oc_isp_unpack_line(raw + (size_t)(y0 ? y0-1 : 1) * bpl, ln[0], w);
    oc_isp_unpack_line(raw + (size_t)y0 * bpl, ln[1], w);
    for (unsigned yy = 0; yy < ch; yy++) {
        unsigned y = y0 + yy;
        oc_isp_unpack_line(raw + (size_t)(y+1<h ? y+1 : h-2) * bpl, ln[2], w);
        const uint16_t *u = ln[0], *c = ln[1], *d = ln[2];
        uint8_t *o = out + (size_t)yy * stride;
        for (unsigned xx = 0; xx < cw;) {
            unsigned x = x0 + xx;
            int idx = (int)((y & 1) * 2 + (x & 1));
#if defined(__clang__) && defined(__SSE2__)
            if (batch && x && x+4<w && xx+4<=cw) {
                four_pixels(u+x,c+x,d+x,idx,ri,bi,inv,p,o);
                xx+=4;
                o+=16;
                continue;
            }
#endif
            float R, G, B;
            unsigned l=x ? x-1 : 1, r=x+1<w ? x+1 : w-2;
            float cross = (u[x] + d[x] + c[l] + c[r]) * 0.25f;
            float diag = (u[l] + u[r] + d[l] + d[r]) * 0.25f;
            if (idx == ri) {
                R = c[x]; G = cross; B = diag;
            } else if (idx == bi) {
                B = c[x]; G = cross; R = diag;
            } else {
                G = c[x];
                float horiz = (c[l] + c[r]) * 0.5f, vert = (u[x] + d[x]) * 0.5f;
                /* Green on a red row has red neighbours left/right. */
                bool red_row = ((idx ^ 1) == ri);
                R = red_row ? horiz : vert;
                B = red_row ? vert : horiz;
            }
            emit(p, (R - blk) * inv, (G - blk) * inv, (B - blk) * inv, o);
            ++xx;
            o+=4;
        }
        uint16_t *t = ln[0];
        ln[0] = ln[1];
        ln[1] = ln[2];
        ln[2] = t;
    }
    free(lines);
    return true;
}

bool oc_isp_bilinear_bgra(const uint8_t *raw, unsigned bpl, unsigned w, unsigned h, const oc_isp_params *p,
                          unsigned x0, unsigned y0, unsigned cw, unsigned ch, uint8_t *out, size_t stride)
{
    return bilinear(raw,bpl,w,h,p,x0,y0,cw,ch,out,stride,true);
}
