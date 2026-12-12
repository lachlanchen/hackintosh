/* Synthetic RAW10 pairs: measure the change from the previous Enhanced
 * pipeline, not an unusually blurry or unbalanced RGB baseline. */
#include "oc_isp.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

enum { W=320, H=256, BPL=32*((W+24)/25)+3, Stride=4*W+5 };
typedef uint8_t Image[H][Stride];
static uint8_t raw[H][BPL];
static Image previous, current, reference;

static int ink(unsigned x, unsigned y)
{
    // Repeated 1- and 2-pixel H strokes on a lighter field.
    unsigned stroke = 1+(x/32)%2;
    return x%16 >= 2 && x%16 < 12 && y%16 >= 2 && y%16 < 14 &&
           (x%16 < 2+stroke || x%16 >= 12-stroke ||
            (y%16 >= 7 && y%16 < 7+stroke));
}

static int sample(unsigned x, unsigned y, unsigned phase)
{
    int g = 32, r=g, b=g;
    if (y>=192) {
        g = r = b = ink(x,y) ? 80 : 352;
    } else if (y>=128) {
        // Same green, strong colour step every 16 pixels.
        g = 200; b = x%32<16 ? 96 : 320; r = 416-b;
    } else if (y>=64) {
        g = 160; b = 208; r = 128;
    }
    return phase==0 ? b*5/8 : phase==3 ? r*5/8 : g;
}

static void scene(unsigned blue, int noise)
{
    unsigned seed = 0x8865 + blue;
    memset(raw,0,sizeof(raw));
    for (unsigned y=0; y<H; ++y) for (unsigned x=0; x<W; ++x) {
        int n = 0;
        if (noise) {
            // Zero-mean triangular noise, independent across sensor sites.
            seed = 1664525*seed+1013904223u;
            n = (int)(seed>>28) - (int)((seed>>12)&15);
        }
        int value = 64 + sample(x,y,((y%2)*2 + x%2)^blue) + n;
        unsigned bit = x/25*256 + x%25*10;
        raw[y][bit/8] |= value << (bit%8);
        raw[y][bit/8+1] |= value >> (8-bit%8);
    }
}

static void process(unsigned blue)
{
    memset(previous,0xac,sizeof(previous));
    memset(current,0xac,sizeof(current));
    oc_isp_balance a={1.6f,1.6f,1,0}, b=a;
    assert(oc_isp_enhanced_bgra(*raw,sizeof(raw),BPL,W,H,blue,&a,*previous,sizeof(previous),Stride));
    assert(oc_isp_rear_detail(*previous,sizeof(previous),Stride,W,H));
    assert(oc_isp_rear_enhanced_bgra(*raw,sizeof(raw),BPL,W,H,blue,&b,*current,sizeof(current),Stride));
    assert(a.red==b.red && a.blue==b.blue && a.exposure==b.exposure);
    for (unsigned y=0; y<H; ++y) {
        for (unsigned x=W*4; x<Stride; ++x) assert(current[y][x]==0xac);
        for (unsigned x=0; x<W; ++x) assert(current[y][x*4+3]==255);
    }
}

static double luma(const uint8_t *p)
{
    return (29*p[0]+150*p[1]+77*p[2])/256.;
}

static double square(double x) { return x*x; }

static double chroma(const Image img, unsigned section)
{
    double e=0, n=0;
    for (unsigned y=section*64+8; y<section*64+56; ++y)
        for (unsigned x=8; x<W-8; ++x) {
            const uint8_t *a = &reference[y][x*4], *b = &img[y][x*4];
            for (unsigned c=0; c<=2; c+=2) {
                e += square((b[c]-b[1])-(a[c]-a[1]));
                ++n;
            }
        }
    return sqrt(e/n);
}

static double contrast(const Image img)
{
    double total[2]={0}, n[2]={0};
    for (unsigned y=200; y<H-8; ++y) for (unsigned x=8; x<W-8; ++x) {
        int i=ink(x,y);
        total[i] += luma(&img[y][x*4]);
        ++n[i];
    }
    return total[0]/n[0]-total[1]/n[1];
}

int main(void)
{
    for (unsigned blue=0; blue<4; ++blue) {
        scene(blue,0);
        process(blue);
        memcpy(reference,previous,sizeof(reference));
        assert(chroma(current,2)==0);
        scene(blue,1);
        process(blue);
        double dark=chroma(current,0)/chroma(previous,0);
        double tint=chroma(current,1)/chroma(previous,1);
        double step=chroma(current,2)/chroma(previous,2);
        double text=contrast(current)/contrast(previous);
        printf("Rear RAW10 phase %u: chroma RMSE ratios shadows %.3f, tint %.3f, edges %.3f; text contrast x%.3f\n",
               blue,dark,tint,step,text);
        assert(dark<.60 && tint<.65 && step<.70 && text>.995 && text<1.005);
    }
}
