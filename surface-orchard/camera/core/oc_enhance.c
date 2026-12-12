/* Streaming RAW10 video. All interpolation is linear-light, before tone mapping. */
#define __STDC_WANT_LIB_EXT1__ 1
#include "oc_isp.h"
#include <math.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

enum { MaxWidth = 800, MaxHeight = 600, Black = 64, Range = 1023 - Black };
static uint8_t tone[8192];
static pthread_once_t tone_once = PTHREAD_ONCE_INIT;

static float clamp(float v, float lo, float hi)
{
    return fminf(fmaxf(v, lo), hi);
}

static void make_tone(void)
{
    for (unsigned i = 0; i < sizeof(tone); ++i) {
        double x = i / (4.0 * Range);
        // Continuous slope at the knee. Leave headroom for white-balanced highlights.
        if (x > .72) x = 1 - .28 * exp((.72 - x) / .28);
        const double srgb = x <= .0031308 ? 12.92 * x : 1.055 * pow(x, 1 / 2.4) - .055;
        tone[i] = (uint8_t)lround(255 * srgb);
    }
}

static unsigned sample(const uint8_t *row, unsigned x)
{
    unsigned bit = x % 25 * 10;
    const uint8_t *s = row + x / 25 * 32 + bit / 8;
    return ((s[0] | (s[1] << 8)) >> (bit % 8)) & 1023;
}

static float update(float previous, float target)
{
    return previous + clamp((target - previous) * .08f, -.018f, .018f);
}

static oc_isp_balance metering(const uint8_t *raw, size_t bpl, unsigned w, unsigned h,
                               unsigned blue, oc_isp_balance previous)
{
    float rsum = 0, gsum = 0, bsum = 0, light = 0;
    unsigned n = 0, neutrals = 0;
    for (unsigned y = 0; y < h; y += 12) {
        const uint8_t *a = raw + y * bpl, *b = a + bpl;
        for (unsigned x = 0; x < w; x += 12) {
            unsigned c[4] = {sample(a, x), sample(a, x+1), sample(b, x), sample(b, x+1)};
            float r = (float)c[blue ^ 3] - Black, bl = (float)c[blue] - Black;
            float g1 = (float)c[blue ^ 1] - Black, g2 = (float)c[blue ^ 2] - Black;
            float g = (g1 + g2) * .5f;
            ++n;
            light += fmaxf(0, g);
            // Do not neutralize saturated objects, deep shadows or high-contrast edges.
            if (g < 45 || g > 810 || fabsf(g1 - g2) > g * .12f + 5 ||
                r < g * .43f || r > g * .88f || bl < g * .43f || bl > g * .88f) continue;
            rsum += r;
            gsum += g;
            bsum += bl;
            ++neutrals;
        }
    }
    float red = 1.6f, blueGain = 1.6f;
    if (neutrals >= 8 && neutrals * 16 >= n) {
        red = clamp(gsum / rsum, 1.28f, 2.06f);
        blueGain = clamp(gsum / bsum, 1.28f, 2.06f);
    }
    // Bounded midtone lift; avoid trying to turn a dark scene into daylight.
    float exposure = clamp(1 + (.23f - light / (n * Range)) * 2, .90f, 1.38f);
    if (previous.exposure == 0) return (oc_isp_balance){red, blueGain, exposure};
    return (oc_isp_balance){update(previous.red, red), update(previous.blue, blueGain),
                            update(previous.exposure, exposure)};
}

typedef struct {
    uint16_t unpacked[MaxWidth];
    float mosaic[5][MaxWidth+4];
    float green[5][MaxWidth+4];
    float chroma[5][MaxWidth+4];
    float filtered[3][MaxWidth+2];
} Lines;

static void load_row(Lines *rows, const uint8_t *src, unsigned w, unsigned y, unsigned blue,
                     oc_isp_balance gains)
{
    float *m = rows->mosaic[y % 5] + 2;
    const unsigned first = (y ^ (blue >> 1) ^ blue) & 1;
    float colour = ((y ^ (blue >> 1)) & 1) ? gains.red : gains.blue;
    oc_isp_unpack_line(src, rows->unpacked, w);
    for (unsigned x = 0; x < w; x += 2) {
        m[x+first] = (rows->unpacked[x+first] - Black) * colour;
        m[x+1-first] = rows->unpacked[x+1-first] - Black;
    }
    m[-2] = m[2]; m[-1] = m[1];
    m[w] = m[w-2]; m[w+1] = m[w-3];
}

static unsigned reflect(int y, int h)
{
    return (unsigned)(y < 0 ? -y : y >= h ? 2*h - 2 - y : y);
}

static float estimate(float a, float b, float curvature)
{
    // Limit second-order correction at colour boundaries and on noisy flats.
    float limit = fabsf(a-b) * .5f + 4;
    return (a+b) * .5f + clamp(curvature * .25f, -limit, limit);
}

static void reconstruct(Lines *rows, unsigned w, int h, int y, unsigned blue)
{
    const float *u2 = rows->mosaic[reflect(y-2,h) % 5] + 2;
    const float *u  = rows->mosaic[reflect(y-1,h) % 5] + 2;
    const float *m  = rows->mosaic[y % 5] + 2;
    const float *d  = rows->mosaic[reflect(y+1,h) % 5] + 2;
    const float *d2 = rows->mosaic[reflect(y+2,h) % 5] + 2;
    float *g = rows->green[y % 5] + 2, *delta = rows->chroma[y % 5] + 2;
    const int first = (y ^ (blue >> 1) ^ blue) & 1;
    // Blend two Hamilton-Adams style estimates. Steep changes downweight
    // interpolation across the edge. A noise floor avoids hard direction flips.
    for (int x = first; x < (int)w; x += 2) {
        float cx = 2*m[x] - m[x-2] - m[x+2], cy = 2*m[x] - u2[x] - d2[x];
        float gx = estimate(m[x-1], m[x+1], cx), gy = estimate(u[x], d[x], cy);
        float dx = 12 + fabsf(m[x-1]-m[x+1]) + fabsf(cx);
        float dy = 12 + fabsf(u[x]-d[x]) + fabsf(cy);
        float wx = dy*dy / (dx*dx + dy*dy);
        g[x] = gy + wx * (gx - gy);
        g[x+1-2*first] = m[x+1-2*first];
        delta[x] = m[x] - g[x];
    }
    g[-2] = g[2]; g[-1] = g[1];
    g[w] = g[w-2]; g[w+1] = g[w-3];
    if (first) { delta[-1] = delta[1]; delta[w+1] = delta[w-3]; }
    else { delta[-2] = delta[2]; delta[w] = delta[w-2]; }
}

// Keep red-minus-green and blue-minus-green independent. Reject both
// chromatic edges and luminance edges, even when one difference is zero.
static void filter_chroma(Lines *rows, int w, int h, int y, unsigned blue)
{
    const int first = (y ^ (blue >> 1) ^ blue) & 1;
    const float *chroma[3], *green[3];
    for (int i = 0; i < 3; ++i) {
        unsigned row = reflect(y+2*i-2,h) % 5;
        chroma[i] = rows->chroma[row] + 2;
        green[i] = rows->green[row] + 2;
    }
    const float *m = chroma[1], *g = green[1];
    float *restrict dst = rows->filtered[y % 3] + 1;
    for (ptrdiff_t x = first; x < w; x += 2) {
        float sum = 0, total = 1.25f;
        const float inverse = 1 / (2304 + .8f*fmaxf(0, g[x]));
        for (int i = 0; i < 3; ++i) {
            const float *c = chroma[i], *l = green[i];
            for (int dx = -2; dx <= 2; dx += 2) {
                if (!dx && i == 1) continue;
                float dc = c[x+dx]-m[x], dg = l[x+dx]-g[x];
                float t = fmaxf(0, 1 - (dc*dc + .18f*dg*dg)*inverse);
                sum += t*t*dc;
                total += t*t;
            }
        }
        dst[x] = m[x] + sum / total;
    }
    if (first) dst[-1] = dst[1];
    else dst[w] = dst[w-2];
}

static uint8_t encode(float v)
{
    return tone[(unsigned)clamp(4*v+.5f, 0, (float)(sizeof(tone)-1))];
}

static const float *differences(const Lines *rows, unsigned y, bool rear)
{
    return rear ? rows->filtered[y % 3] + 1 : rows->chroma[y % 5] + 2;
}

static void render(const Lines *rows, unsigned w, int h, int y, unsigned blue,
                   float gain, uint8_t *out, bool rear)
{
    const float *u = differences(rows, reflect(y-1,h), rear);
    const float *m = differences(rows, y, rear);
    const float *d = differences(rows, reflect(y+1,h), rear);
    const float *g = rows->green[y % 5] + 2;
    const bool redRow = (y ^ (blue >> 1)) & 1;
    const int first = (redRow ^ blue) & 1;
    for (int x = 0; x < (int)w; x++, out += 4) {
        // Interpolate colour differences rather than smoothing detail in RGB.
        bool site = (x & 1) == first;
        float a = site ? m[x] : (m[x-1] + m[x+1]) * .5f;
        float b = site ? (u[x-1] + u[x+1] + d[x-1] + d[x+1]) * .25f : (u[x] + d[x]) * .5f;
        float r = redRow ? a : b, bl = redRow ? b : a;
        // Gentler chroma matrix than Original; equal-channel fields stay neutral.
        out[2] = encode(gain * (g[x] + 1.32f*r - .10f*bl));
        out[1] = encode(gain * (g[x] - .16f*r - .12f*bl));
        out[0] = encode(gain * (g[x] - .04f*r + 1.34f*bl));
        out[3] = 255;
    }
}

static bool enhance(const uint8_t *raw, size_t bytes, unsigned bpl,
                    unsigned w, unsigned h, oc_bayer order, oc_isp_balance *balance,
                    uint8_t *out, size_t capacity, size_t stride, bool rear)
{
    if (rear && (w < 8 || h < 8)) return false;
    if (!raw || !balance || !out || w < 4 || h < 4 || w > MaxWidth || h > MaxHeight ||
        ((w|h) & 1) || (unsigned)order > OC_BAYER_RGGB || bpl < (w+24)/25*32 ||
        bytes != (size_t)bpl*h || stride < 4*w || stride > capacity/h) return false;
    uintptr_t src = (uintptr_t)raw, dst = (uintptr_t)out;
    if (bytes > UINTPTR_MAX-src || stride*h > UINTPTR_MAX-dst ||
        (dst >= src ? dst-src < bytes : src-dst < stride*h)) return false;
    if (balance->exposure != 0 && !(balance->exposure >= .90f && balance->exposure <= 1.38f &&
        balance->red >= 1.28f && balance->red <= 2.06f && balance->blue >= 1.28f && balance->blue <= 2.06f))
        return false;
    Lines *rows = malloc(sizeof(*rows));
    if (!rows) return false;
    pthread_once(&tone_once, make_tone);
    oc_isp_balance gains = metering(raw, bpl, w, h, order, *balance);
    // Two rows for green, two more for rear chroma, one for interpolation.
    const unsigned delay = rear ? 5 : 3;
    for (unsigned y = 0; y < h+delay; ++y) {
        if (y < h) load_row(rows, raw + (size_t)y*bpl, w, y, order, gains);
        if (y >= 2 && y-2 < h) reconstruct(rows, w, h, y-2, order);
        if (rear && y >= 4 && y-4 < h) filter_chroma(rows, w, h, y-4, order);
        if (y >= delay)
            render(rows, w, h, y-delay, order, gains.exposure, out + (y-delay)*stride, rear);
    }
    memset_s(rows, sizeof(*rows), 0, sizeof(*rows));
    free(rows);
    if (rear && !oc_isp_rear_detail(out, capacity, stride, w, h)) return false;
    *balance = gains;
    return true;
}

bool oc_isp_enhanced_bgra(const uint8_t *raw, size_t bytes, unsigned bpl,
                          unsigned w, unsigned h, oc_bayer order, oc_isp_balance *balance,
                          uint8_t *out, size_t capacity, size_t stride)
{
    return enhance(raw, bytes, bpl, w, h, order, balance, out, capacity, stride, false);
}

bool oc_isp_rear_enhanced_bgra(const uint8_t *raw, size_t bytes, unsigned bpl,
                               unsigned w, unsigned h, oc_bayer order, oc_isp_balance *balance,
                               uint8_t *out, size_t capacity, size_t stride)
{
    return enhance(raw, bytes, bpl, w, h, order, balance, out, capacity, stride, true);
}

enum { Radius = 3, Span = Radius*2+1 };
typedef struct {
    uint8_t luma[Span][MaxWidth];
    int sum[MaxWidth], squares[MaxWidth];
} Detail;

static void add_row(Detail *d, const uint8_t *p, unsigned w, unsigned y)
{
    uint8_t *line=d->luma[y%Span];
    for (unsigned x=0; x<w; ++x, p+=4) {
        int v = (29*p[0] + 150*p[1] + 77*p[2] + 128) >> 8;
        int old = line[x];
        d->sum[x] += v - old;
        d->squares[x] += v*v - old*old;
        line[x] = (uint8_t)v;
    }
}

static void detail_pixel(uint8_t *p, int value, int sum, int squares, int n)
{
    float inv = 1.0f / n, mean = sum * inv;
    float variance = fmaxf(0, squares * inv - mean*mean);
    if (variance >= 384 || variance < .01f) return;
    // Suppress small luma fluctuations in flats, enhance mid-contrast
    // texture and taper to zero at hard edges to avoid outlines.
    float amount = variance < 32 ? -.38f * (1 - variance/32) :
        .50f * clamp((variance-32)/64, 0, 1) * clamp((384-variance)/224, 0, 1);
    float delta = clamp(amount * (value - mean), -6, 6);
    int shift = (int)(delta + (delta < 0 ? -.5f : .5f));
    // One common shift keeps chroma, black, pure colours and clipped whites intact.
    int lo = p[0] < p[1] ? p[0] : p[1], hi = p[0] > p[1] ? p[0] : p[1];
    if (p[2] < lo) lo = p[2];
    if (p[2] > hi) hi = p[2];
    if (shift < -lo) shift = -lo;
    if (shift > 255-hi) shift = 255-hi;
    p[0] += shift; p[1] += shift; p[2] += shift;
}

bool oc_isp_rear_detail(uint8_t *bgra, size_t capacity, size_t stride, unsigned w, unsigned h)
{
    if (!bgra || w < Span || w > MaxWidth || h < Span || h > MaxHeight ||
        stride < 4*w || stride > capacity/h || stride*h > UINTPTR_MAX-(uintptr_t)bgra) return false;
    Detail *d = calloc(1,sizeof(*d));
    if (!d) return false;
    // Running column moments use only unmodified rows, including at the
    // borders. The cropped support never wraps across opposite edges.
    for (unsigned y=0; y<Radius; ++y) add_row(d,bgra+y*stride,w,y);
    for (unsigned y=0; y<h; ++y) {
        if (y+Radius<h) add_row(d,bgra+(y+Radius)*stride,w,y+Radius);
        else {
            const uint8_t *old = d->luma[(y+Radius)%Span];
            for (unsigned x=0; x<w; ++x) {
                d->sum[x] -= old[x];
                d->squares[x] -= old[x]*old[x];
            }
        }
        unsigned rows = (y+Radius<h ? y+Radius+1 : h) - (y>Radius ? y-Radius : 0);
        int sum = 0, squares = 0;
        for (unsigned x=0; x<Radius; ++x) {
            sum += d->sum[x]; squares += d->squares[x];
        }
        for (unsigned x=0; x<w; ++x) {
            if (x+Radius<w) { sum += d->sum[x+Radius]; squares += d->squares[x+Radius]; }
            if (x>Radius) { sum -= d->sum[x-Radius-1]; squares -= d->squares[x-Radius-1]; }
            unsigned columns = (x+Radius<w ? x+Radius+1 : w) - (x>Radius ? x-Radius : 0);
            detail_pixel(bgra+y*stride+x*4, d->luma[y%Span][x], sum, squares, rows*columns);
        }
    }
    memset_s(d, sizeof(*d), 0, sizeof(*d));
    free(d);
    return true;
}
