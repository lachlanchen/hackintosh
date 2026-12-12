/* Synthetic RAW10 field, independent of Bayer phase or output orientation. */
#include "oc_isp.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

enum { W=800,H=600,BPL=1024, Stride=W*4+4, Cols=51, Rows=39 };
static uint8_t raw[H][BPL], pixels[H][Stride];
static float grid[Rows][Cols];

static float shading(unsigned x, unsigned y)
{
    float u = (x+.5f)*(Cols-1)/W, v = (y+.5f)*(Rows-1)/H;
    int i=u, j=v;
    float l = grid[j][i], r = grid[j][i+1];
    float a = grid[j+1][i], b = grid[j+1][i+1];
    return (l+(r-l)*(u-i))*(j+1-v)+(a+(b-a)*(u-i))*(v-j);
}

enum light { Flat, Backlit, Dark, Hot, Profile, Radial };

static void field(enum light scene, unsigned order)
{
    memset(raw,0,sizeof raw);
    for (unsigned y=0; y<H; y+=2) for (unsigned x=0; x<W; x+=2) {
        float u=(x+1.f-W/2)/(W/2), v=(y+1.f-H/2)/(W/2);
        float f=1 + .39f*(u*u+v*v);
        float value=280;
        if (scene==Profile) value/=shading(x,y);
        if (scene==Backlit && x<W/2) value/=f*f;
        if (scene==Radial) value/=f*f;
        if (scene==Dark) value=16;
        if (scene==Hot) value=936;
        for (unsigned site=0;site<4;++site) {
            int phase=site^order;
            int sample=64+(int)lroundf(value*(phase==0 || phase==3 ? .625f : 1.f));
            assert(sample>=0 && sample<=1023);
            unsigned col=x+site%2, row=y+site/2;
            unsigned bit=(col/25)*256 + (col%25)*10;
            raw[row][bit/8] |= sample << (bit%8);
            raw[row][bit/8+1] |= sample >> (8-bit%8);
        }
    }
}

static double process(unsigned order, bool rear, oc_isp_balance *balance)
{
    memset(pixels,0xab,sizeof pixels);
    assert((rear ? oc_isp_rear_enhanced_bgra : oc_isp_enhanced_bgra)
           (*raw,sizeof raw,BPL,W,H,order,balance,*pixels,sizeof pixels,Stride));
    double center=0,edge=0;
    for (unsigned y=0; y<H; ++y) {
        for (unsigned i=W*4;i<Stride;++i) assert(pixels[y][i]==0xab);
        for (unsigned x=0;x<W;++x) {
            uint8_t *p=pixels[y]+4*x;
            assert(p[3]==255);
            if ((x<48 || x>=W-48) && (y<48 || y>=H-48)) edge += p[1];
            if (x>=W/2-48 && x<W/2+48 && y>=H/2-48 && y<H/2+48) center += p[1];
        }
    }
    return (center-edge)/(96*96);
}

static double check(unsigned order, enum light scene)
{
    field(scene,order);
    oc_isp_balance state={0};
    return process(order,true,&state);
}

int main(int argc, char **argv)
{
    if (argc==2 && !strcmp(argv[1],"--time")) {
        oc_isp_balance balance={0};
        field(Radial,0);
        process(0,true,&balance);
        const clock_t begin=clock();
        for (unsigned i=0;i<32;++i)
            assert(oc_isp_rear_enhanced_bgra(*raw,sizeof raw,BPL,W,H,0,&balance,*pixels,sizeof pixels,Stride));
        printf("Rear radial chart CPU ms/frame: %.3f\n",1000.*(clock()-begin)/CLOCKS_PER_SEC/32);
        return 0;
    }
    if (argc==2 && !strcmp(argv[1],"--reference")) {
        for (unsigned k=0;k<5;++k) {
            for (unsigned j=0;j<Rows;++j) for (unsigned i=0;i<Cols;++i) {
                float v;
                if (scanf("%f",&v)!=1 || !(v>=.75f && v<=4.f)) return 1;
                grid[j][i]=v;
            }
            printf("%.4f\n",check(0,Profile));
        }
        return 0;
    }
    if (argc!=1) return 1;
    for (unsigned order=0;order<4;++order) {
        for (unsigned scene=Flat;scene<=Hot;++scene) {
            oc_isp_balance state={0};
            field(scene,order);
            double diff=process(order,true,&state);
            assert(state.falloff==0 && (scene==Backlit || fabs(diff)<.1));
        }
        oc_isp_balance front={0}, rear={0};
        field(Radial,order);
        double base=process(order,false,&front), corrected=process(order,true,&rear);
        assert(front.falloff==0 && rear.falloff>.65f && rear.falloff<=1);
        assert(base>30 && corrected>0 && corrected<.8*base);
        if (!order) printf("Rear radial field: center-corner gap %.2f to %.2f levels\n",base,corrected);
        float was=rear.falloff;
        field(Dark,order);
        assert(fabs(process(order,true,&rear))<.1);
        assert(rear.falloff<was && was-rear.falloff<.0181f);
        rear.falloff=NAN;
        assert(!oc_isp_rear_enhanced_bgra(*raw,sizeof raw,BPL,W,H,order,&rear,*pixels,sizeof pixels,Stride));
    }
    puts("Passed: flat, one-sided, dim and near-clip fields, rear falloff and four Bayer orders.");
    return 0;
}
