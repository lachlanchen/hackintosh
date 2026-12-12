#pragma once
#include "OrchardFrontVideo.h"

// Scene-only connection. The rear ID and colour-bar probes never produce this packet.
#define OC_REAR_MAGIC 0x3156524fu
#define OC_REAR_VERSION 1u
enum { OCRearConnection=1, OCRearReadLive=3, OCRearVideoWidth=800, OCRearVideoHeight=600, OCRearStride=1024,
       OCRearBytes=OCRearVideoHeight*OCRearStride, OCRearRate=24 };
typedef struct { OCFrontHeader header; uint8_t raw[OCRearBytes]; } OCRearPacket;
#ifdef __cplusplus
static_assert(sizeof(OCRearPacket)==614448, "rear ABI layout");
#else
_Static_assert(sizeof(OCRearPacket)==614448, "rear ABI layout");
#endif

static inline bool oc_rear_payload(const OCRearPacket *p) {
    // 800 columns are exactly 32 IPU3 groups. Ignore six pad bits in each group.
    for (unsigned i=0;i<OCRearBytes;i+=32) {
        for (unsigned j=0;j<31;++j) if (p->raw[i+j]) return true;
        if (p->raw[i+31]&3) return true;
    }
    return false;
}

static inline bool oc_rear_valid(const OCRearPacket *p,size_t n,uint64_t now,
                                 uint64_t lastSequence,uint64_t lastNS) {
    if (!p || n!=sizeof(*p)) return false;
    const OCFrontHeader *h=&p->header;
    if (h->magic!=OC_REAR_MAGIC || h->version!=OC_REAR_VERSION || h->headerBytes!=sizeof(*h) ||
        h->width!=OCRearVideoWidth || h->height!=OCRearVideoHeight || h->stride!=OCRearStride ||
        h->payloadBytes!=OCRearBytes || h->scene!=1 || h->sequence<=lastSequence ||
        h->hostNS<=lastNS || h->hostNS>INT64_MAX || h->hostNS>now || now-h->hostNS>300000000ull)
        return false;
    return oc_rear_payload(p);
}
