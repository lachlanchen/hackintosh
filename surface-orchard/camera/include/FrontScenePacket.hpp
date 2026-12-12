#pragma once
#include "OrchardFrontVideo.h"

// Ignore the six pad bits per IPU3 block and unused pixels in the final block.
// A completely zero payload can also mean a never-written DMA allocation.
inline bool frontHasPayload(const OCFrontPacket &p) {
    static_assert(OCFrontWidth==25*25+15 && OCFrontStride==26*32, "fixed RAW10 crop");
    for (unsigned y=0;y<OCFrontHeight;++y) {
        const uint8_t *row=p.raw+y*OCFrontStride;
        for (unsigned block=0;block<26;++block) {
            const uint8_t *src=row+32*block;
            const unsigned bytes=block==25 ? 18 : 31;
            for (unsigned j=0;j<bytes;++j) if (src[j]) return true;
            if (src[bytes] & (block==25 ? 0x3f : 0x03)) return true;
        }
    }
    return false;
}

// Stage into private memory. The caller must confirm teardown before copyout.
inline bool frontScenePacket(OCFrontPacket &p,const uint8_t *data,unsigned w,unsigned h,
                             unsigned stride,size_t size,uint64_t seq,uint64_t observedUS) {
    if (!data || w!=OCFrontWidth || h!=OCFrontHeight || stride!=OCFrontStride ||
        size!=OCFrontBytes || !seq || !observedUS || observedUS>INT64_MAX/1000) return false;
    __builtin_memcpy(p.raw,data,OCFrontBytes);
    p.header={OC_FRONT_MAGIC,OC_FRONT_VERSION,sizeof(p.header),w,h,stride,OCFrontBytes,1,
              seq,observedUS*1000};
    return true;
}
