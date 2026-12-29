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
    if (w >= 8 && h >= 8)
        assert(oc_isp_rear_enhanced_bgra(src+1,bytes,bpl,w,h,blue,&b,dst+1,size,stride));
    else
        assert(!oc_isp_rear_enhanced_bgra(src+1,bytes,bpl,w,h,blue,&b,dst+1,size,stride));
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
        assert((w==800 ? oc_isp_rear_enhanced_bgra : oc_isp_enhanced_bgra)
               (raw,bytes,bpl,w,h,order,&gains,b,size,stride));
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

static void rear_texture(void)
{
    enum {w=160, h=120, stride=4*w+5};
    uint8_t src[h*stride], dst[h*stride];
    memset(src,0x5a,sizeof(src));
    unsigned seed=0x8865;
    for (unsigned y=0; y<h; ++y) for (unsigned x=0; x<w; ++x) {
        seed = 1664525*seed+1013904223u;
        int v = y<40 ? 80+(int)(seed>>29)-4 :
                y<80 ? (x/4%2 ? 104 : 80) : (x>=80 ? 220 : 35);
        uint8_t *p=src+y*stride+4*x;
        p[0]=v; p[1]=v+10; p[2]=v-10; p[3]=255;
    }
    memcpy(dst,src,sizeof(src));
    assert(!oc_isp_rear_detail(NULL,sizeof(dst),stride,w,h));
    assert(!oc_isp_rear_detail(dst,sizeof(dst)-1,stride,w,h));
    assert(!oc_isp_rear_detail(dst,sizeof(dst),4*w-1,w,h));
    assert(!oc_isp_rear_detail(dst,SIZE_MAX,SIZE_MAX,w,h));
    assert(!oc_isp_rear_detail(dst,sizeof(dst),stride,6,h));
    assert(!memcmp(src,dst,sizeof(src)));
    assert(oc_isp_rear_detail(dst,sizeof(dst),stride,w,h));
    double noise[2]={0}, detail[2]={0};
    for (unsigned y=0; y<h; ++y) {
        for (unsigned x=0; x<w; ++x) {
            unsigned i=y*stride+4*x;
            int shift=dst[i]-src[i];
            assert(abs(shift)<=6 && dst[i+1]-src[i+1]==shift && dst[i+2]-src[i+2]==shift && dst[i+3]==255);
            if (y>=84) assert(!shift);
            for (unsigned j=0; j<2; ++j) {
                int v=(j ? dst : src)[i];
                if (y<36) noise[j] += (v-79.5)*(v-79.5);
                if (y>=44 && y<76) detail[j] += abs(v-92);
            }
        }
        assert(!memcmp(src+y*stride+4*w,dst+y*stride+4*w,stride-4*w));
    }
    printf("Synthetic rear texture: contrast x%.3f, flat noise RMS x%.3f, hard edges unchanged\n",
           detail[1]/detail[0],sqrt(noise[1]/noise[0]));
    assert(detail[1] > detail[0]*1.25 && noise[1] < noise[0]*.8);
}

// Independent cropped-window reference: no moving sums, row cache or SIMD.
static int detail_shift(const uint8_t *luma, unsigned w, unsigned h, unsigned x, unsigned y)
{
    int sum=0, squares=0, count=0;
    for (unsigned i=y>3 ? y-3 : 0; i<=y+3 && i<h; ++i)
        for (unsigned j=x>3 ? x-3 : 0; j<=x+3 && j<w; ++j) {
            int value=luma[i*w+j];
            sum+=value;
            squares+=value*value;
            ++count;
        }
    float inverse=1.f/count, mean=sum*inverse;
    float v=squares*inverse-mean*mean;
    if (v<.01f || v>=384.f) return 0;
    float factor=v<32.f ? -.38f*(1.f-v/32.f) :
        .5f*fminf(1.f,(v-32.f)/64.f)*fminf(1.f,(384.f-v)/224.f);
    float delta=factor*(luma[y*w+x]-mean);
    return (int)roundf(fmaxf(-6.f,fminf(6.f,delta)));
}

static void detail_windows(void)
{
    uint32_t seed=0x8865;
    unsigned pixels=0, bright=0, dark=0, clipped=0;
    for (unsigned w=7; w<=800; ++w) {
        const unsigned h=7+w%11, stride=4*w+w%13, offset=w%16;
        const size_t size=offset+stride*h;
        uint8_t *src=malloc(size), *dst=malloc(size), *luma=malloc(w*h);
        assert(src && dst && luma);
        memset(src,0x95,size);
        for (unsigned y=0; y<h; ++y) for (unsigned x=0; x<w; ++x) {
            uint8_t *p=src+offset+y*stride+4*x;
            seed=1664525u*seed+1013904223u;
            unsigned v=seed>>24;
            switch ((x/32+w)%6) {
            case 0: p[0]=p[1]=p[2]=v; break;
            case 1: p[0]=p[1]=p[2]=112+(v&7); break;
            case 2: p[0]=v&1; p[1]=48+(v&31); p[2]=80; break;
            case 3: p[0]=220; p[1]=176+(v&31); p[2]=254+(v&1); break;
            case 4: p[0]=p[1]=p[2]=255; break;
            default: p[0]=64+(v&31); p[1]=80+(v&31); p[2]=96+(v&31); break;
            }
            p[3]=(uint8_t)seed;
            luma[y*w+x]=(29*p[0]+150*p[1]+77*p[2]+128)/256;
        }
        memcpy(dst,src,size);
        assert(oc_isp_rear_detail(dst+offset,stride*h,stride,w,h));
        for (unsigned y=0; y<h; ++y) for (unsigned x=0; x<w; ++x) {
            uint8_t *p=src+offset+y*stride+4*x;
            int shift=detail_shift(luma,w,h,x,y), target=shift;
            for (unsigned i=0; i<3; ++i) {
                if (p[i]+shift<0) shift=-p[i];
                if (p[i]+shift>255) shift=255-p[i];
            }
            for (unsigned i=0; i<3; ++i) p[i]+=shift;
            ++pixels;
            bright+=shift>0;
            dark+=shift<0;
            clipped+=target!=shift;
        }
        assert(!memcmp(dst,src,size));
        free(luma); free(dst); free(src);
    }
    assert(bright && dark && clipped);
    printf("Rear detail: %u pixels across 794 widths match the direct reference, %u shifts clipped.\n",
           pixels,clipped);
}

static void comparison_frames(void)
{
    uint32_t seed=0x7251;
    // All supported widths, including scalar tails, then both video formats.
    // Hash the state and unaligned output (including padding) in the caller.
    for (unsigned rear=0; rear<2; ++rear) for (unsigned order=0; order<4; ++order) {
        for (unsigned n=rear ? 8 : 4; n<=812; n+=2) {
            unsigned w=n<=800 ? n : (n%4 ? 640 : 800);
            unsigned h=n<=800 ? 8+(n%10) : w/4*3;
            unsigned bpl=(w+24)/25*32+3, stride=4*w+n%7;
            oc_isp_balance gains={1.6f,1.7f,1,.63f};
            uint8_t *src=malloc(bpl*h+1), *dst=malloc(stride*h+2);
            assert(src && dst);
            memset(dst,0xa7,stride*h+2);
            for (unsigned i=0; i<bpl*h; ++i) {
                seed=seed*1664525+1013904223u;
                src[i+1]=(uint8_t)(seed>>24);
            }
            assert((rear ? oc_isp_rear_enhanced_bgra : oc_isp_enhanced_bgra)
                   (src+1,bpl*h,bpl,w,h,order,&gains,dst+1,stride*h,stride));
            assert(fwrite(dst,1,stride*h+2,stdout)==stride*h+2);
            assert(fwrite(&gains,1,sizeof gains,stdout)==sizeof gains);
            free(dst); free(src);
        }
    }
}

int main(int argc, char **argv)
{
    if (argc==2 && !strcmp(argv[1],"--comparison-frames")) {
        comparison_frames();
        return 0;
    }
    unsigned count = argc==2 && !strcmp(argv[1],"--time") ? 32 : 1;
    assert(argc==1 || count==32);
    reject();
    adapt();
    rear_texture();
    detail_windows();
    for (unsigned order=0; order<4; order++) {
        for (unsigned w=4; w<84; w+=2) flat(w,w+6,order);
        flat(4,4,order);
        detail(640,480,order,order ? 1 : count);
        detail(800,600,order,order ? 1 : count);
    }
    puts("PASS: edge detail, four phases, tone, exposure, padded boundaries and invalid buffers");
}
