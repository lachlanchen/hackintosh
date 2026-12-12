// Compare the production path with single-site interpolation on identical RAW10 data.
#include "../camera/core/oc_isp.c"
#include <assert.h>
#include <stdio.h>
#include <time.h>

static uint32_t seed=0x88655693;
static uint8_t noise(void) {
    seed=seed*1664525u+1013904223u;
    return (uint8_t)(seed>>24);
}

static void unpack(void) {
    for (unsigned w=1;w<=2592;++w) {
        unsigned bytes=(w+24)/25*32;
        uint8_t *raw=malloc(bytes+1);
        uint16_t *out=malloc(w*sizeof(*out));
        assert(raw && out);
        for (unsigned i=0;i<bytes;++i) raw[i+1]=noise();
        oc_isp_unpack_line(raw+1,out,w);
        for (unsigned x=0;x<w;++x) {
            unsigned bit=x/25*256+x%25*10, want=0;
            for (unsigned n=0;n<10;++n)
                want|=((raw[1+(bit+n)/8]>>((bit+n)%8))&1u)<<n;
            assert(out[x]==want);
        }
        free(out);
        free(raw);
    }
}

static void compare(unsigned w,unsigned h,unsigned x,unsigned y,unsigned cw,unsigned ch,
                    unsigned pad,oc_bayer order,bool measure) {
    unsigned bpl=(w+24)/25*32+pad, stride=4*cw+pad;
    size_t bytes=(size_t)stride*ch;
    uint8_t *raw=malloc(bpl*h+1), *a=malloc(bytes+1), *b=malloc(bytes+1);
    assert(raw && a && b);
    for (unsigned i=0;i<bpl*h;++i) raw[1+i]=noise();
    memset(a,0x5a,bytes+1);
    memset(b,0x5a,bytes+1);
    oc_isp_params p;
    oc_isp_defaults(&p);
    p.order=order;
    if (pad) {
        p.black=49.25f;
        p.digital_gain=1.1875f;
        p.wb_r=1.421f;
        p.wb_b=2.135f;
    }
    assert(bilinear(raw+1,bpl,w,h,&p,x,y,cw,ch,a+1,stride,false));
    assert(oc_isp_bilinear_bgra(raw+1,bpl,w,h,&p,x,y,cw,ch,b+1,stride));
    assert(!memcmp(a,b,bytes+1));
    if (measure) {
        const unsigned count=20;
        double elapsed[2]={0,0};
        for (unsigned i=0;i<count;++i) {
            for (unsigned k=0;k<2;++k) {
                unsigned fast=(k+i)%2;
                const clock_t t=clock();
                assert(bilinear(raw+1,bpl,w,h,&p,x,y,cw,ch,(fast?b:a)+1,stride,fast));
                elapsed[fast]+=(double)(clock()-t);
            }
            assert(!memcmp(a,b,bytes+1));
        }
        printf("%u x %u synthetic CPU ms/frame over %u pairs: scalar %.3f, production %.3f\n",
               w,h,count,elapsed[0]*1000/(count*CLOCKS_PER_SEC),elapsed[1]*1000/(count*CLOCKS_PER_SEC));
    }
    free(b);
    free(a);
    free(raw);
}

int main(int argc,char **argv) {
    bool measure=argc==2 && !strcmp(argv[1],"--time");
    assert(argc==1 || measure);
    unpack();
    for (unsigned i=0;i<4;++i) {
        for (unsigned w=2;w<=57;++w) {
            for (unsigned x=0;x<3 && x<w;++x) {
                for (unsigned right=0;right<3 && x+right<w;++right)
                    compare(w,7,x,right,w-x-right,7-x-right,(x+right)%3,(oc_bayer)i,false);
            }
        }
    }
    compare(640,480,0,0,640,480,0,OC_BAYER_BGGR,measure);
    compare(800,600,0,0,800,600,0,OC_BAYER_BGGR,measure);
    compare(2592,1944,1911,1459,677,485,7,OC_BAYER_GRBG,false);
    puts("PASS: exact Bayer interpolation on synthetic front, rear, crop, edge and padded rows.");
}
