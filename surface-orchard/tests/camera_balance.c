/* Synthetic neutral patches, competing chromaticities and poor evidence.
 * The optional profile input contains only proposed neutral R/G and B/G. */
#include "oc_isp.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

enum { W=192, H=144, BPL=((W+24)/25)*32+1, PITCH=W*4+5 };
static uint8_t raw[H][BPL], pixels[H][PITCH];

static bool competing(unsigned x, unsigned y)
{
    return (x/24+y/24)%4 == 1;
}

static void pack(unsigned x, unsigned y, int sample)
{
    assert(sample >= 0 && sample <= 1023);
    unsigned i = x/25*256 + x%25*10;
    raw[y][i/8] |= sample << (i%8);
    raw[y][i/8+1] |= sample >> (8-i%8);
}

static void scene(float r, float b, unsigned blue, bool mixed)
{
    unsigned seed = 12345 + blue;
    memset(raw,0,sizeof raw);
    for (unsigned y=0; y<H; ++y) for (unsigned x=0; x<W; ++x) {
        bool patch = mixed && competing(x,y);
        float red = patch ? (r > .67f ? .55f : .88f) : r;
        float blueRatio = patch ? (r > .67f ? .65f : .41f) : b;
        int g = 120 + ((x/24+3*(y/24))%6)*50;
        unsigned site = (2*(y%2)+x%2)^blue;
        float ratio = site == 0 ? blueRatio : site == 3 ? red : 1.f;
        seed = seed*1664525u + 1013904223u;
        int noise = (int)(seed>>29)-(int)((seed>>9)&7);
        pack(x,y,64 + (int)lroundf(g*ratio) + noise);
    }
}

static double render(bool rear, unsigned blue, bool mixed, oc_isp_balance *state)
{
    memset(pixels,0xac,sizeof pixels);
    assert((rear ? oc_isp_rear_enhanced_bgra : oc_isp_enhanced_bgra)
           (*raw,sizeof raw,BPL,W,H,blue,state,*pixels,sizeof pixels,PITCH));
    unsigned count=0;
    double sum=0;
    for (unsigned y=0; y<H; ++y) {
        for (unsigned i=4*W; i<PITCH; ++i) assert(pixels[y][i]==0xac);
        if (y%24<7 || y%24>=17) continue;
        for (unsigned x=0; x<W; ++x) {
            if (x%24<7 || x%24>=17 || (mixed && competing(x,y))) continue;
            const uint8_t *p = &pixels[y][4*x];
            assert(p[3]==255);
            int r=p[2]-p[1], b=p[0]-p[1];
            sum += r*r+b*b;
            count += 2;
        }
    }
    return sqrt(sum/count);
}

static double trials(bool rear, float red, float blue, bool mixed)
{
    double sum=0;
    for (unsigned order=0; order<4; ++order) {
        oc_isp_balance state={0};
        scene(red,blue,order,mixed);
        const double error=render(rear,order,mixed,&state);
        sum += error*error;
    }
    return sqrt(sum/4);
}

static void no_evidence(bool rear)
{
    oc_isp_balance state={0};
    scene(.93f,.38f,0,false);
    render(rear,0,false,&state);
    float red=state.red, blue=state.blue;
    assert(red<1.15f && blue>2.4f);
    for (unsigned step=0; step<4; ++step) {
        if (step<2) memset(raw,step ? 0xff : 0,sizeof raw);
        else scene(step==2 ? .24f : 1.6f,.34f,0,false);
        render(rear,0,false,&state);
        assert(state.red==red && state.blue==blue);
    }
    scene(.50f,.66f,0,false);
    for (unsigned step=0; step<110; ++step) {
        oc_isp_balance old=state;
        render(rear,0,false,&state);
        assert(fabsf(state.red-old.red)<=.0181f && fabsf(state.blue-old.blue)<=.0181f);
    }
    assert(fabsf(state.red-2)<.04f && fabsf(state.blue-1.f/.66f)<.04f);
}

int main(int argc, char **argv)
{
    if (argc==2 && !strcmp(argv[1],"--reference")) {
        for (unsigned i=0; i<12; ++i) {
            float r,b;
            if (scanf("%f %f",&r,&b)!=2 || !(r>=.25f && b>=.25f && r<=1.25f && b<=1.25f))
                return 1;
            printf("%.4f %.4f\n",trials(i>=6,r,b,false),trials(i>=6,r,b,true));
        }
        return 0;
    }
    if (argc!=1) return 1;
    const float pairs[][2]={{.49f,.68f},{.52f,.64f},{.57f,.49f},{.62f,.62f},
                            {.68f,.52f},{.75f,.42f},{.9f,.39f},{.98f,.37f}};
    for (unsigned rear=0; rear<2; ++rear) {
        double worst=0;
        for (unsigned i=0;i<sizeof pairs/sizeof pairs[0];++i) {
            for (unsigned mixed=0; mixed<2; ++mixed) {
                double rmse=trials(rear,pairs[i][0],pairs[i][1],mixed);
                if (rmse>worst) worst=rmse;
            }
        }
        printf("%s synthetic lighting: worst neutral RMSE %.2f\n",rear ? "Rear" : "Front",worst);
        assert(worst<3);
        no_evidence(rear);
    }
    puts("Passed: competing colors, low evidence, gain slew and recovery.");
    return 0;
}
