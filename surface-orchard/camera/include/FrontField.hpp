#pragma once
#include "FrontScenePacket.hpp"
#include "OrchardBarStrip.h"

namespace orchard {
enum class Field { standard, wide, full };
struct Window {
    unsigned x,y,w,h;
    bool bin;
    constexpr unsigned width() const { return w/(bin?2:1); }
    constexpr unsigned height() const { return h/(bin?2:1); }
};
constexpr Window window(Field f) {
    if (f==Field::full) return {32,18,2560,1920,true};
    if (f==Field::wide) return {672,498,1280,960,true};
    return {992,738,640,480,false};
}

// Keep the Bayer phase while halving 1280x960. Combine only sites of the
// same colour in each 4x4 block. Never pass through the CIO2 line padding.
inline bool downsample(const uint8_t *src,size_t length,unsigned stride,OCFrontPacket &p,
                       uint64_t seq,uint64_t us) {
    if (!src || stride!=1664 || length!=960*stride || !seq || !us || us>INT64_MAX/1000)
        return false;
    __builtin_memset(p.raw,0,OCFrontBytes);
    for (unsigned y=0;y<480;++y) {
        auto a=src+(2*y-(y&1))*stride, b=a+2*stride;
        auto dst=p.raw+y*OCFrontStride;
        for (unsigned x=0;x<640;++x) {
            unsigned i=2*x-(x&1);
            unsigned v=(oc_bar_sample(a,i)+oc_bar_sample(a,i+2)+
                        oc_bar_sample(b,i)+oc_bar_sample(b,i+2)+2)/4;
            unsigned bit=(x%25)*10;
            auto q=dst+(x/25)*32+bit/8;
            q[0]|=uint8_t(v<<(bit%8));
            q[1]|=uint8_t(v>>(8-bit%8));
        }
    }
    p.header={OC_FRONT_MAGIC,OC_FRONT_VERSION,sizeof(p.header),OCFrontWidth,OCFrontHeight,
              OCFrontStride,OCFrontBytes,1,seq,us*1000};
    return true;
}
}
