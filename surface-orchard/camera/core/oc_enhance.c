/* Streaming RAW10 video. All interpolation is linear-light, before tone mapping. */
#define __STDC_WANT_LIB_EXT1__ 1
#include "oc_isp.h"
#include <math.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#if defined(__SSE2__) && defined(__clang__) && !defined(OC_ISP_SCALAR)
#include <emmintrin.h>
#define OC_FOUR_PIXELS 1
#endif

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

enum { Bins = 68, Step = 12, MaxSamples = ((MaxWidth+Step-1)/Step)*((MaxHeight+Step-1)/Step) };
typedef struct { float r, g, b; } Neutral;
_Static_assert(MaxSamples <= UINT16_MAX, "Metering histogram overflow");

static float median(const uint16_t bins[Bins], unsigned count)
{
    unsigned sum = 0;
    for (unsigned i = 0; i < Bins; ++i) {
        sum += bins[i];
        if (sum > count/2) return (i+.5f)/64;
    }
    return 0;
}

// Squared distance in half-widths on the 800 x 600 OV8865 mode only.
static float radius2(float x, float y)
{
    float u = (x-400.f)/400.f, v = (y-300.f)/400.f;
    return u*u + v*v;
}

typedef struct { float inner, outer; unsigned inside, outside; } Quadrant;

static float falloff_strength(const Quadrant quadrant[4])
{
    float strength = 1.f;
    for (unsigned i = 0; i < 4; ++i) {
        Quadrant q = quadrant[i];
        if (q.inside < 32 || q.outside < 32) return 0;
        float near = q.inner/q.inside, far = q.outer/q.outside;
        if (near < 70 || near > 720 || far < 24) return 0;
        strength = fminf(strength, clamp((.85f - far/near)*3.5f, 0, 1));
    }
    return strength;
}

static oc_isp_balance metering(const uint8_t *raw, size_t bpl, unsigned w, unsigned h,
                               unsigned blue, oc_isp_balance previous, Neutral *sites, bool rear)
{
    const bool lens = rear && w == 800 && h == 600;
    Quadrant sectors[4] = {0};
    float light = 0;
    unsigned n = 0, count = 0;
    uint16_t redBins[Bins] = {0}, blueBins[Bins] = {0};
    for (unsigned y = 0; y < h; y += Step) {
        const uint8_t *a = raw + y * bpl, *b = a + bpl;
        for (unsigned x = 0; x < w; x += Step) {
            unsigned c[4] = {sample(a, x), sample(a, x+1), sample(b, x), sample(b, x+1)};
            float r = (float)c[blue ^ 3] - Black, bl = (float)c[blue] - Black;
            float g1 = (float)c[blue ^ 1] - Black, g2 = (float)c[blue ^ 2] - Black;
            float g = (g1 + g2) * .5f;
            ++n;
            light += fmaxf(0, g);
            if (lens) {
                Quadrant *q = &sectors[(x>=400) + 2*(y>=300)];
                float d = radius2(x+1, y+1);
                if (d < .15f) { q->inner += g; ++q->inside; }
                if (d > .62f) { q->outer += g; ++q->outside; }
            }
            if (g < 45 || g > 810 || fabsf(g1 - g2) > g * .12f + 5) continue;
            // Bound the joint R/G, B/G region instead of clipping each gain
            // to daylight. Warm illuminants raise R/G as B/G falls.
            float rg = r/g, bg = bl/g;
            if (rg < .45f || rg > 1.04f || bg < .335f || bg > .76f ||
                rg+bg < .99f || rg+bg > 1.45f || .5f*rg+bg > 1.015f) continue;
            ++redBins[(unsigned)(rg*64)];
            ++blueBins[(unsigned)(bg*64)];
            sites[count++] = (Neutral){r,g,bl};
        }
    }
    float red = previous.exposure ? previous.red : 1.6f;
    float blueGain = previous.exposure ? previous.blue : 1.6f;
    if (count >= 8 && count * 16 >= n) {
        float mr = median(redBins,count), mb = median(blueBins,count);
        unsigned used = 0;
        Neutral total = {0};
        for (unsigned i = 0; i < count; ++i) {
            Neutral s = sites[i];
            float limit = .055f*s.g + 3;
            if (fabsf(s.r - mr*s.g) > limit || fabsf(s.b - mb*s.g) > limit) continue;
            total.r += s.r; total.g += s.g; total.b += s.b;
            ++used;
        }
        if (used >= 8 && used * 16 >= n && 2*used > count) {
            red = clamp(total.g / total.r, 1.0f, 2.15f);
            blueGain = clamp(total.g / total.b, 1.28f, 2.72f);
        }
    }
    // Bounded midtone lift; avoid trying to turn a dark scene into daylight.
    float exposure = clamp(1 + (.23f - light / (n * Range)) * 2, .90f, 1.38f);
    float falloff = lens ? falloff_strength(sectors) : 0;
    if (previous.exposure == 0) return (oc_isp_balance){red, blueGain, exposure, falloff};
    return (oc_isp_balance){update(previous.red, red), update(previous.blue, blueGain),
                            update(previous.exposure, exposure), lens ? update(previous.falloff, falloff) : 0};
}

typedef struct {
    uint16_t unpacked[MaxWidth];
    float mosaic[5][MaxWidth+4];
    float green[5][MaxWidth+4];
    float chroma[5][MaxWidth+4];
    float filtered[3][MaxWidth+2];
} Lines;

// Metering is finished before the first mosaic row is unpacked.
typedef union { Lines lines; Neutral sites[MaxSamples]; } Scratch;
_Static_assert(sizeof(Scratch) == sizeof(Lines), "Unexpected video scratch growth");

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

#ifdef OC_FOUR_PIXELS
// One Bayer phase at a time. Only the alternating chroma sites (including
// their reflected border) are initialized, so never fetch the gaps.
static inline __m128 sites4(const float *p)
{
    return (__m128){p[0],p[2],p[4],p[6]};
}

static inline void put_sites4(float *p, __m128 v)
{
    p[0]=v[0]; p[2]=v[1]; p[4]=v[2]; p[6]=v[3];
}

static inline __m128 magnitude4(__m128 v)
{
    return _mm_andnot_ps(_mm_set1_ps(-0.f),v);
}

static inline __m128 estimate4(__m128 a, __m128 b, __m128 curvature, __m128 difference)
{
    __m128 limit = difference*.5f + 4.f;
    return (a+b)*.5f + _mm_min_ps(_mm_max_ps(curvature*.25f,-limit),limit);
}
#endif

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
    int x = first;
#ifdef OC_FOUR_PIXELS
    for (; x+6 < (int)w; x+=8) {
        __m128 site = sites4(m+x);
        __m128 left = sites4(m+x-1), right = sites4(m+x+1);
        __m128 up = sites4(u+x), down = sites4(d+x);
        __m128 cx = 2.f*site - sites4(m+x-2) - sites4(m+x+2);
        __m128 cy = 2.f*site - sites4(u2+x) - sites4(d2+x);
        __m128 ex = magnitude4(left-right), ey = magnitude4(up-down);
        __m128 gx = estimate4(left,right,cx,ex), gy = estimate4(up,down,cy,ey);
        __m128 dx = 12.f + ex + magnitude4(cx), dy = 12.f + ey + magnitude4(cy);
        __m128 wx = dy*dy / (dx*dx + dy*dy);
        __m128 value = gy + wx*(gx-gy);
        __m128 a = first ? left : value, b = first ? value : right;
        _mm_storeu_ps(g+x-first,_mm_unpacklo_ps(a,b));
        _mm_storeu_ps(g+x-first+4,_mm_unpackhi_ps(a,b));
        put_sites4(delta+x,site-value);
    }
#endif
    for (; x < (int)w; x += 2) {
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
    ptrdiff_t x = first;
#ifdef OC_FOUR_PIXELS
    for (; x+6 < w; x+=8) {
        __m128 color = sites4(m+x), luma = sites4(g+x);
        __m128 sum = _mm_setzero_ps(), total = _mm_set1_ps(1.25f);
        __m128 inverse = 1.f / (2304.f + .8f*_mm_max_ps(_mm_setzero_ps(),luma));
        // Keep neighbor order identical to the scalar path, including
        // the two sequential multiplications by the green difference.
        for (int i=0; i<3; ++i) {
            for (int dx=-2; dx<=2; dx+=2) {
                if (!dx && i==1) continue;
                __m128 dc = sites4(chroma[i]+x+dx)-color, dg = sites4(green[i]+x+dx)-luma;
                __m128 t = _mm_max_ps(_mm_setzero_ps(),1.f - (dc*dc + .18f*dg*dg)*inverse);
                sum += t*t*dc;
                total += t*t;
            }
        }
        put_sites4(dst+x,color + sum/total);
    }
#endif
    for (; x < w; x += 2) {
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

#ifdef OC_FOUR_PIXELS
typedef int Indices __attribute__((vector_size(16)));

static inline Indices tone_indices(__m128 v)
{
    __m128 value = v*4.f + .5f;
    value = _mm_min_ps(_mm_max_ps(value,_mm_setzero_ps()),_mm_set1_ps(sizeof(tone)-1));
    return (Indices)_mm_cvttps_epi32(value);
}

// Only alternating differences exist on each row. Load the three real
// sites (including the reflected border) rather than reading empty lanes.
static inline __m128 across(const float *m, int first)
{
    float a=m[-first], b=m[2-first], c=m[4-first];
    float ab=(a+b)*.5f, bc=(b+c)*.5f;
    return first ? (__m128){ab,b,bc,c} : (__m128){a,ab,b,bc};
}

static inline __m128 between(const float *u, const float *d, int first)
{
    u -= 1-first; d -= 1-first;
    float ab=(u[0]+u[2]+d[0]+d[2])*.25f, bc=(u[2]+u[4]+d[2]+d[4])*.25f;
    float m=(u[2]+d[2])*.5f;
    return first ? (__m128){(u[0]+d[0])*.5f,ab,m,bc} : (__m128){ab,m,bc,(u[4]+d[4])*.5f};
}
#endif

static void render(const Lines *rows, unsigned w, int h, int y, unsigned blue,
                   oc_isp_balance gains, uint8_t *out, bool rear)
{
    const float *u = differences(rows, reflect(y-1,h), rear);
    const float *m = differences(rows, y, rear);
    const float *d = differences(rows, reflect(y+1,h), rear);
    const float *g = rows->green[y % 5] + 2;
    const bool redRow = (y ^ (blue >> 1)) & 1;
    const int first = (redRow ^ blue) & 1;
    int x = 0;
#ifdef OC_FOUR_PIXELS
    for (; x+4 <= (int)w; x+=4, out+=16) {
        __m128 a=across(m+x,first), b=between(u+x,d+x,first);
        __m128 r=redRow ? a : b, bl=redRow ? b : a;
        __m128 green=_mm_loadu_ps(g+x), gain=_mm_set1_ps(gains.exposure);
        if (gains.falloff>0) {
            __m128 dx=(_mm_set1_ps(x)+(__m128){.5f,1.5f,2.5f,3.5f}-400.f)/400.f;
            float dy=(y+.5f-300)/400.f;
            __m128 signal=_mm_min_ps(_mm_max_ps((green-16.f)/56.f,_mm_setzero_ps()),_mm_set1_ps(1));
            gain *= 1.f + (.32f*gains.falloff)*(dx*dx+dy*dy)*signal;
        }
        Indices ir=tone_indices(gain*(green+1.32f*r-.10f*bl));
        Indices ig=tone_indices(gain*(green-.16f*r-.12f*bl));
        Indices ib=tone_indices(gain*(green-.04f*r+1.34f*bl));
        for (unsigned lane=0; lane<4; ++lane) {
            out[4*lane]=tone[ib[lane]];
            out[4*lane+1]=tone[ig[lane]];
            out[4*lane+2]=tone[ir[lane]];
            out[4*lane+3]=255;
        }
    }
#endif
    for (; x < (int)w; x++, out += 4) {
        // Interpolate colour differences rather than smoothing detail in RGB.
        bool site = (x & 1) == first;
        float a = site ? m[x] : (m[x-1] + m[x+1]) * .5f;
        float b = site ? (u[x-1] + u[x+1] + d[x-1] + d[x+1]) * .25f : (u[x] + d[x]) * .5f;
        float r = redRow ? a : b, bl = redRow ? b : a;
        float gain = gains.exposure;
        if (gains.falloff > 0) {
            // Achromatic, bounded to 1.5x in the corners. Do not lift the noise floor.
            float signal = clamp((g[x]-16.f)/56.f, 0, 1);
            gain *= 1 + .32f*gains.falloff*radius2(x+.5f, y+.5f)*signal;
        }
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
        balance->red >= 1.0f && balance->red <= 2.15f && balance->blue >= 1.28f && balance->blue <= 2.72f &&
        balance->falloff >= 0 && balance->falloff <= 1))
        return false;
    Scratch *scratch = malloc(sizeof(*scratch));
    if (!scratch) return false;
    pthread_once(&tone_once, make_tone);
    oc_isp_balance gains = metering(raw, bpl, w, h, order, *balance, scratch->sites, rear);
    Lines *rows = &scratch->lines;
    // Two rows for green, two more for rear chroma, one for interpolation.
    const unsigned delay = rear ? 5 : 3;
    for (unsigned y = 0; y < h+delay; ++y) {
        if (y < h) load_row(rows, raw + (size_t)y*bpl, w, y, order, gains);
        if (y >= 2 && y-2 < h) reconstruct(rows, w, h, y-2, order);
        if (rear && y >= 4 && y-4 < h) filter_chroma(rows, w, h, y-4, order);
        if (y >= delay)
            render(rows, w, h, y-delay, order, gains, out + (y-delay)*stride, rear);
    }
    memset_s(scratch, sizeof(*scratch), 0, sizeof(*scratch));
    free(scratch);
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

static inline void detail_span(uint8_t *row, const Detail *d, unsigned w, unsigned y,
                               unsigned rows, unsigned first, unsigned end)
{
    unsigned left = first > Radius ? first-Radius : 0;
    unsigned right = first+Radius < w ? first+Radius : w;
    int sum = 0, squares = 0;
    for (unsigned k=left; k<right; ++k) {
        sum += d->sum[k]; squares += d->squares[k];
    }
    for (unsigned x=first; x<end; ++x) {
        if (right<w) {
            sum += d->sum[right]; squares += d->squares[right];
            ++right;
        }
        detail_pixel(row+4*x, d->luma[y%Span][x], sum, squares, rows*(right-left));
        if (x>=Radius) {
            sum -= d->sum[left]; squares -= d->squares[left];
            ++left;
        }
    }
}

#ifdef OC_FOUR_PIXELS
// Four overlapping seven-column windows. All integer moments fit in
// 32 bits, including a solid white 7 x 7 patch. Keep scalar FP order.
static inline __m128 moments4(const int *columns)
{
    __m128i total = _mm_setzero_si128();
    for (unsigned i=0; i<Span; ++i)
        total = _mm_add_epi32(total,_mm_loadu_si128((const __m128i *)(columns+i)));
    return _mm_cvtepi32_ps(total);
}

static inline void detail4(uint8_t *p, const Detail *d, unsigned x, unsigned y, float inverse)
{
    const __m128 zero = _mm_setzero_ps(), one = _mm_set1_ps(1);
    const __m128 mean = moments4(d->sum+x-Radius)*inverse;
    const __m128 variance = moments4(d->squares+x-Radius)*inverse - mean*mean;
    const __m128 active = _mm_and_ps(_mm_cmpge_ps(variance,_mm_set1_ps(.01f)),
                                     _mm_cmplt_ps(variance,_mm_set1_ps(384)));
    if (!_mm_movemask_ps(active)) return;
    const __m128 flat = _mm_cmplt_ps(variance,_mm_set1_ps(32));
    const __m128 smooth = -.38f*(1.f-variance/32.f);
    const __m128 sharpen = .50f * _mm_min_ps(one,_mm_max_ps(zero,(variance-32.f)/64.f))
        * _mm_min_ps(one,_mm_max_ps(zero,(384.f-variance)/224.f));
    const __m128 amount = _mm_or_ps(_mm_and_ps(flat,smooth),_mm_andnot_ps(flat,sharpen));
    const __m128i zeros = _mm_setzero_si128();
    int packed;
    memcpy(&packed,d->luma[y%Span]+x,sizeof(packed));
    const __m128i luma = _mm_unpacklo_epi8(_mm_cvtsi32_si128(packed),zeros);
    const __m128 value = _mm_cvtepi32_ps(_mm_unpacklo_epi16(luma,zeros));
    const __m128 delta = _mm_and_ps(active,_mm_max_ps(_mm_set1_ps(-6),
        _mm_min_ps(_mm_set1_ps(6),amount*(value-mean))));
    const __m128 half = _mm_or_ps(_mm_set1_ps(.5f),_mm_and_ps(delta,_mm_set1_ps(-0.f)));
    const __m128i shift = _mm_cvttps_epi32(delta+half);

    // Limit one common signed shift by each pixel's BGR headroom.
    // Only the low byte is broadcast; the alpha lane is never changed.
    const __m128i rgb = _mm_loadu_si128((const __m128i *)p), mask = _mm_set1_epi32(255);
    const __m128i green = _mm_srli_epi32(rgb,8), red = _mm_srli_epi32(rgb,16);
    const __m128i low = _mm_and_si128(mask,_mm_min_epu8(rgb,_mm_min_epu8(green,red)));
    const __m128i high = _mm_and_si128(mask,_mm_max_epu8(rgb,_mm_max_epu8(green,red)));
    const __m128i bounded = _mm_max_epi16(_mm_sub_epi32(zeros,low),
        _mm_min_epi16(_mm_sub_epi32(mask,high),shift));
    const __m128i s = _mm_and_si128(mask,bounded);
    const __m128i changes = _mm_or_si128(s,_mm_or_si128(_mm_slli_epi32(s,8),_mm_slli_epi32(s,16)));
    _mm_storeu_si128((__m128i *)p,_mm_add_epi8(rgb,changes));
}
#endif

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
        uint8_t *row = bgra+y*stride;
        unsigned x = 0;
#ifdef OC_FOUR_PIXELS
        detail_span(row,d,w,y,rows,0,Radius);
        const float inverse = 1.f/(rows*Span);
        for (x=Radius; x+3+Radius<w; x+=4) detail4(row+4*x,d,x,y,inverse);
#endif
        detail_span(row,d,w,y,rows,x,w);
    }
    memset_s(d, sizeof(*d), 0, sizeof(*d));
    free(d);
    return true;
}
