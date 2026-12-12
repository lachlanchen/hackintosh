#pragma once
#include "OrchardRearVideo.h"
#include "RearCalibration.hpp"

namespace orchard::rear {
// The SVGA binning profile uses PLL2's 72 MHz SCLK, not the CSI-2 data rate.
// Preserve the proven four-lane link and line length. Only extend blanking.
constexpr unsigned sclk=72000000, lineClocks=1250, frameLines=sclk/lineClocks/OCRearRate;
constexpr unsigned exposureLines=1152; // 20 ms, in whole sensor lines
static_assert(frameLines==2400 && exposureLines+8<frameLines, "SVGA timing");

template<class Dev>
const char *prepareScene(Dev &dev) {
    // Reproduce the measured setup while still in standby. No bars are streamed.
    if (prepareBars(dev)!=Bars::passed) return "rear standby or ID refused";
    constexpr struct { uint16_t reg; uint8_t value; } controls[]={
        {0x380e,frameLines>>8},{0x380f,frameLines&255},
        {0x3500,0},{0x3501,exposureLines>>4},{0x3502,(exposureLines&15)<<4},
        {0x3508,1},{0x3509,0}, // 2x analogue gain
        {0x5e00,0}
    };
    for (auto v:controls)
        if (!dev.lit() || !dev.writeByte(v.reg,v.value)) return "rear scene setup refused";
    for (auto v:controls)
        if (!selected(dev,v.reg,v.value)) return "rear scene readback failed";
    if (!selected(dev,0x0100,0) || !matches(dev)) return "rear standby not confirmed";
    return nullptr;
}

inline bool packet(OCRearPacket &dest,const uint8_t *data,unsigned width,unsigned height,
                   unsigned stride,size_t bytes,uint64_t sequence,uint64_t us) {
    if (!data || width!=OCRearVideoWidth || height!=OCRearVideoHeight || stride!=OCRearStride ||
        bytes!=OCRearBytes || !sequence || !us || us>INT64_MAX/1000) return false;
    __builtin_memcpy(dest.raw,data,OCRearBytes);
    if (!oc_rear_payload(&dest)) return false;
    dest.header={OC_REAR_MAGIC,OC_REAR_VERSION,sizeof(dest.header),width,height,stride,OCRearBytes,
                 1,sequence,us*1000};
    return true;
}
}
