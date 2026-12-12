#include "oc_isp.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static void pack(uint8_t *row, unsigned x, unsigned value)
{
    assert(value <= 1023);
    unsigned start = (x/25)*256 + (x%25)*10;
    for (unsigned bit = 0; bit < 10; ++bit) {
        unsigned i = start + bit;
        row[i/8] = (row[i/8] & ~(1u << (i%8))) | (((value >> bit) & 1) << (i%8));
    }
}

static void flat(unsigned w, unsigned h, oc_bayer blue)
{
    unsigned bpl = (w+24)/25*32+3, stride = w*4+5;
    size_t bytes = bpl*h, size = stride*h;
    uint8_t *src = malloc(bytes+1), *dst = malloc(size+1);
    assert(src && dst);
    memset(src, 0xff, bytes+1);
    memset(dst, 0x5a, size+1);
    for (unsigned y=0; y<h; y++) for (unsigned x=0; x<w; x++) {
        unsigned phase = 2*(y%2)+x%2;
        pack(src+1+y*bpl, x, phase == blue || phase == (blue^3) ? 214 : 304);
    }
    oc_isp_balance b = {0};
    assert(oc_isp_enhanced_bgra(src+1,bytes,bpl,w,h,blue,&b,dst+1,size,stride));
    assert(dst[0] == 0x5a && dst[1] > 110 && dst[1] < 150);
    for (unsigned y=0; y<h; y++) for (unsigned x=0; x<stride; x++) {
        unsigned want = x >= w*4 ? 0x5a : (x%4 == 3) ? 255 : dst[1];
        assert(dst[1+y*stride+x] == want);
    }
    free(src);
    free(dst);
}

static void reject(void)
{
    uint8_t src[128] = {0}, dst[64] = {0};
    oc_isp_balance b = {0};
    assert(!oc_isp_enhanced_bgra(src,127,32,4,4,0,&b,dst,64,16));
    assert(!oc_isp_enhanced_bgra(src,128,32,4,4,0,&b,dst,63,16));
    assert(!oc_isp_enhanced_bgra(src,128,32,4,4,0,&b,dst,SIZE_MAX,SIZE_MAX));
    assert(!oc_isp_enhanced_bgra(src,128,32,4,4,0,&b,src+7,64,16));
    assert(!oc_isp_enhanced_bgra(src,128,32,4,4,4,&b,dst,64,16));
    assert(!oc_isp_enhanced_bgra(src,128,32,3,4,0,&b,dst,64,16));
    assert(!oc_isp_enhanced_bgra(src,128,32,4,4,0,NULL,dst,64,16));
    assert(!oc_isp_enhanced_bgra(src,128,32,4,4,0,&b,NULL,64,16));
    assert(!oc_isp_enhanced_bgra(src,128,32,4,4,0,&b,dst,64,15));
    assert(!oc_isp_enhanced_bgra(src,128,32,2,4,0,&b,dst,64,16));
    assert(b.exposure == 0 && dst[3] == 0);
    b.exposure = NAN;
    assert(!oc_isp_enhanced_bgra(src,128,32,4,4,0,&b,dst,64,16));
    assert(dst[3] == 0);
}

static void adapt(void)
{
    enum { w=100, h=100, bpl=128 };
    uint8_t src[bpl*h] = {0}, dst[w*h*4];
    oc_isp_balance b = {0};
    for (int step=0; step<5; ++step) {
        unsigned value[5][4] = {{184,304,304,224}, {214,304,304,214},
                                {64,64,64,64}, {1023,1023,1023,1023}, {100,200,200,700}};
        for (unsigned y=0; y<h; y++) for (unsigned x=0; x<w; x++)
            pack(src+y*bpl, x, value[step][2*(y%2)+x%2]);
        oc_isp_balance old = b;
        if (step==4) b = (oc_isp_balance){0};
        assert(oc_isp_enhanced_bgra(src,sizeof(src),bpl,w,h,0,&b,dst,sizeof(dst),w*4));
        if (!step) {
            assert(b.red == 1.5f && b.blue == 2.0f);
            assert(dst[0] == dst[1] && dst[1] == dst[2]);
        } else if (step==4) {
            assert(b.red == 1.6f && b.blue == 1.6f && dst[2] > dst[1] && dst[1] > dst[0]);
        } else {
            assert(fabsf(b.red-old.red)<.0181f && fabsf(b.blue-old.blue)<.0181f);
            assert(fabsf(b.exposure-old.exposure)<.0181f);
            if (step==2) assert(!(dst[0] | dst[1] | dst[2]));
        }
    }
}

static unsigned chart(unsigned x, unsigned y)
{
    if (y < 160) return x/13%2 ? 360 : 80;
    if (y < 280) return y/8%2 ? 80 : 360;
    if (y < 380) return (x+y)/14%2 ? 360 : 80;
    return 8*(unsigned)lround(27.5+16*sin(x*.63)*cos(y*.37));
}

static void detail(unsigned w, unsigned h, oc_bayer order, unsigned count)
{
    unsigned bpl = (w+24)/25*32, stride = w*4;
    size_t bytes = bpl*h, size = stride*h;
    uint8_t *raw = calloc(bytes,1), *a = malloc(size), *b = malloc(size);
    assert(raw && a && b);
    for (unsigned y=0; y<h; y++) for (unsigned x=0; x<w; x++) {
        unsigned i = 2*(y%2)+x%2, v = chart(x,y);
        pack(raw+y*bpl, x, 64+(i==order || i==(order^3) ? v*5/8 : v));
    }
    oc_isp_params p;
    oc_isp_defaults(&p);
    p.order = order;
    oc_isp_balance gains = {0};
    double elapsed[2] = {0}, error[2] = {0}, colour[2] = {0};
    for (unsigned i=0; i<count; ++i) {
        clock_t t = clock();
        assert(oc_isp_bilinear_bgra(raw,bpl,w,h,&p,0,0,w,h,a,stride));
        elapsed[0] += clock()-t;
        t = clock();
        assert(oc_isp_enhanced_bgra(raw,bytes,bpl,w,h,order,&gains,b,size,stride));
        elapsed[1] += clock()-t;
    }
    for (unsigned y=0; y<h; y++) for (unsigned x=0; x<w; x++) {
        double v = chart(x,y)/959.0;
        double want = round(255*(1.055*pow(v,1/2.4)-.055));
        for (int j=0; j<2; ++j) {
            const uint8_t *px = (j ? b : a) + y*stride + x*4;
            assert(px[3] == 255);
            for (unsigned c=0; c<3; ++c) error[j] += (want-px[c])*(want-px[c]);
            colour[j] += abs(px[0]-px[1])+abs(px[2]-px[1]);
        }
    }
    if (order == OC_BAYER_BGGR) {
        printf("%ux%u synthetic chart original/enhanced: RGB RMSE %.3f/%.3f, false colour %.3f/%.3f",
            w,h,sqrt(error[0]/(3*w*h)),sqrt(error[1]/(3*w*h)),colour[0]/(2*w*h),colour[1]/(2*w*h));
        if (count>1) printf(", CPU ms/frame %.3f/%.3f",
            1000*elapsed[0]/CLOCKS_PER_SEC/count,1000*elapsed[1]/CLOCKS_PER_SEC/count);
        puts("");
    }
    assert(error[1] < error[0] && colour[1] < colour[0]);
    free(raw); free(a); free(b);
}

int main(int argc, char **argv)
{
    unsigned count = argc==2 && !strcmp(argv[1],"--time") ? 32 : 1;
    assert(argc==1 || count==32);
    reject();
    adapt();
    for (unsigned order=0; order<4; order++) {
        for (unsigned w=4; w<84; w+=2) flat(w,w+6,order);
        flat(4,4,order);
        detail(640,480,order,order ? 1 : count);
        detail(800,600,order,order ? 1 : count);
    }
    puts("PASS: edge detail, four phases, tone, exposure, padded boundaries and invalid buffers");
}
