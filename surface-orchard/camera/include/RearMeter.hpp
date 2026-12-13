#pragma once
#include "OrchardRearVideo.h"

namespace orchard::rear::meter {
// Linear RAW10 samples before any display gain, correction, mirror or gamma.
// One BGGR tile per 20 x 20 cells. No allocations or floating point in kernel.
struct Light {
    unsigned mean, highlights, count;
};

inline unsigned raw(const uint8_t *line, unsigned x) {
    const unsigned bit=x%25*10;
    const auto v=line+x/25*32+bit/8;
    return ((v[0] | (v[1]<<8)) >> (bit%8)) & 1023;
}

inline Light measure(const OCRearPacket &frame) {
    static_assert(OCRearVideoWidth==800 && OCRearVideoHeight==600 && OCRearStride==1024);
    unsigned sum=0,high=0,count=0;
    for (unsigned y=10;y<600;y+=20) {
        const auto row=frame.raw+y*OCRearStride;
        for (unsigned x=10;x<800;x+=20) {
            const unsigned green=(raw(row,x+1)+raw(row+OCRearStride,x)+1)/2;
            const unsigned weight=(x>=200 && x<600 && y>=150 && y<450) ? 3 : 1;
            const unsigned level=green>64 ? green-64 : 0;
            sum+=weight*(level>768 ? 768 : level);
            if (level>=912) high+=weight;
            count+=weight;
        }
    }
    return {(sum+count/2)/count,high,count};
}

struct Exposure {
    unsigned lines=1152, gain=256;
    unsigned energy() const { return lines*gain; }
    bool valid() const { return lines>=24 && lines<=1152 && gain>=128 && gain<=512; }
};

// 57,600 sensor lines/s. Prefer up to two complete half-mains cycles.
// Shorter shutters are necessary below the single-period, 1x threshold.
template<unsigned mains>
inline Exposure choose(unsigned energy) {
    static_assert(mains==50 || mains==60);
    constexpr unsigned period=57600/(2*mains);
    if (energy<24*128) energy=24*128;
    if (energy>2*period*512) energy=2*period*512;
    const unsigned lines=energy>=2*period*128 ? 2*period :
                         energy>=period*128 ? period : energy/128;
    return {lines,(energy+lines/2)/lines};
}

template<unsigned mains>
inline Exposure propose(Exposure current, Light light) {
    if (!current.valid() || light.count!=1800 || light.mean>768 || light.highlights>light.count)
        return current;
    const unsigned energy=current.energy();
    unsigned next=energy;
    if (light.highlights*20>light.count && light.mean>204) {
        // Protect useful highlights without chasing isolated bright points.
        const unsigned limit=light.highlights*4>light.count ? energy/2 : energy*3/4;
        const unsigned normal=energy*184/light.mean;
        next=normal>limit ? normal : limit;
    } else if (light.mean<164 || light.mean>204) {
        const unsigned level=light.mean ? light.mean : 1;
        const unsigned target=energy*184/level;
        next=target<energy/2 ? energy/2 : target>energy*2 ? energy*2 : target;
    }
    return choose<mains>(next);
}
}
