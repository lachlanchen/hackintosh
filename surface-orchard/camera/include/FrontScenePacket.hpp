#pragma once
#include "OrchardFrontVideo.h"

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
