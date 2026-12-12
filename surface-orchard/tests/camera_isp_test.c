/* Host test: IPU3 RAW10 packing round trip and colour recovery through the ISP. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "oc_cio2.h"
#include "oc_isp.h"

static void pack_line(const uint16_t *px, unsigned w, uint8_t *out)
{
    unsigned blocks = (w + 24) / 25;
    memset(out, 0, (size_t)blocks * 32);
    for (unsigned x = 0; x < w; x++) {
        unsigned b = x / 25, i = x % 25, bit = i * 10;
        uint8_t *blk = out + b * 32;
        for (unsigned k = 0; k < 10; k++)
            if (px[x] >> k & 1)
                blk[(bit + k) / 8] |= (uint8_t)(1u << ((bit + k) % 8));
    }
}

int main(void)
{
    const unsigned w = 1296, h = 972, bpl = oc_cio2_bpl(w);
    assert(bpl == 1664);
    assert(oc_cio2_bpl(2592) == 3328);
    uint8_t *raw = calloc((size_t)bpl * h, 1);
    uint16_t *line = malloc(sizeof(uint16_t) * w), *back = malloc(sizeof(uint16_t) * w);
    /* Left half red-ish, right half blue-ish, BGGR layout, black level 64. */
    for (unsigned y = 0; y < h; y++) {
        for (unsigned x = 0; x < w; x++) {
            int idx = (y & 1) * 2 + (x & 1); /* 0=B 1=G 2=G 3=R */
            bool left = x < w / 2;
            unsigned R = left ? 800 : 100, G = 300, B = left ? 100 : 800;
            line[x] = (uint16_t)(idx == 0 ? B : idx == 3 ? R : G);
            if (y == 5)
                line[x] = (uint16_t)((x * 37 + 11) & 0x3ff); /* exercise all bit positions */
        }
        pack_line(line, w, raw + (size_t)y * bpl);
        oc_isp_unpack_line(raw + (size_t)y * bpl, back, w);
        assert(!memcmp(line, back, sizeof(uint16_t) * w));
    }
    /* restore row 5 to the scene so colour checks are clean */
    for (unsigned x = 0; x < w; x++) {
        int idx = (5 & 1) * 2 + (x & 1); bool left = x < w / 2;
        line[x] = (uint16_t)(idx == 0 ? (left ? 100 : 800) : idx == 3 ? (left ? 800 : 100) : 300);
    }
    pack_line(line, w, raw + 5 * bpl);

    oc_isp_params p;
    oc_isp_defaults(&p);
    p.wb_r = p.wb_b = 1.0f;
    const float id[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
    memcpy(p.ccm, id, sizeof(id));
    unsigned qw = w / 2, qh = h / 2;
    uint8_t *img = malloc((size_t)qw * qh * 4);
    oc_isp_quad_bgra(raw, bpl, w, h, &p, img, (size_t)qw * 4);
    uint8_t *L = img + (size_t)(qh / 2) * qw * 4 + 40 * 4, *Rr = img + (size_t)(qh / 2) * qw * 4 + (qw - 40) * 4;
    printf("quad left BGRA %u %u %u, right %u %u %u\n", L[0], L[1], L[2], Rr[0], Rr[1], Rr[2]);
    assert(L[2] > L[1] && L[1] > L[0]);   /* red > green > blue */
    assert(Rr[0] > Rr[1] && Rr[1] > Rr[2]); /* blue > green > red */
    unsigned bw = 600, bh = 400;
    uint8_t *img2 = malloc((size_t)bw * bh * 4);
    assert(!oc_isp_bilinear_bgra(raw, bpl, w, h, NULL, 10, 10, bw, bh, img2, (size_t)bw * 4));
    assert(oc_isp_bilinear_bgra(raw, bpl, w, h, &p, 10, 10, bw, bh, img2, (size_t)bw * 4));
    uint8_t *P = img2 + (size_t)200 * bw * 4 + 100 * 4;
    printf("bilinear left BGRA %u %u %u\n", P[0], P[1], P[2]);
    assert(P[2] > P[1] && P[1] > P[0]);
    oc_isp_stats st;
    oc_isp_stats_raw(raw, bpl, w, h, &p, &st);
    printf("stats r %.3f g %.3f b %.3f luma %.3f samples %u\n", st.mean_r, st.mean_g, st.mean_b, st.mean_luma, st.samples);
    assert(fabs(st.mean_r - st.mean_b) < 0.02 && st.mean_g > 0.2 && st.mean_g < 0.3);
    puts("camera ISP host test passed");
    return 0;
}
