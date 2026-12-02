#pragma once
#include <stddef.h>
#include <stdint.h>

/* A horizontal colour profile, not an image: average 12 Bayer cells per column. */
#define OC_BAR_COLUMNS 48
static inline unsigned oc_bar_sample(const uint8_t *row,unsigned x)
{
    unsigned bit=(x%25)*10;
    const uint8_t *p=row+(x/25)*32+bit/8;
    return ((p[0]|((unsigned)p[1]<<8))>>(bit%8))&1023;
}

static inline int oc_bar_strip(const uint8_t *raw,size_t bytes,unsigned w,unsigned h,
                               unsigned stride,uint8_t out[OC_BAR_COLUMNS*3])
{
    if (!raw || !out || w<96 || w>2592 || h<24 || h>1944 || stride!=((w+49)/50)*64 ||
        bytes!=(size_t)stride*h) return 0;
    unsigned levels=0;
    for (unsigned i=0;i<OC_BAR_COLUMNS;++i) {
        unsigned x=(((2*i+1)*w/(2*OC_BAR_COLUMNS))&~1u);
        unsigned sum[3]={0,0,0};
        for (unsigned j=0;j<12;++j) {
            unsigned y=((2*j+1)*h/24)&~1u;
            const uint8_t *row=raw+y*stride;
            sum[0]+=oc_bar_sample(row+stride,x+1);
            sum[1]+=(oc_bar_sample(row,x+1)+oc_bar_sample(row+stride,x))/2;
            sum[2]+=oc_bar_sample(row,x);
        }
        for (unsigned k=0;k<3;++k) {
            unsigned v=sum[k]/48;
            out[3*i+k]=(uint8_t)v;
            if (i && (v>out[k]+24u || v+24u<out[k])) levels++;
        }
    }
    return levels!=0;
}
