#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

// v1: one private sensor exposure, no caller parameters, no mapped DMA memory.
#define OC_FRONT_SERVICE "OrchardFrontVideo"
#define OC_FRONT_BUNDLE "art.lazying.driver.OrchardFrontVideo"
#define OC_FRONT_VERSION 1u
#define OC_FRONT_MAGIC 0x3156464fu
enum { OCFrontReadScene=0, OCFrontWidth=640, OCFrontHeight=480, OCFrontStride=832,
       OCFrontBytes=OCFrontHeight*OCFrontStride, OCVideoWidth=OCFrontWidth, OCVideoHeight=OCFrontHeight };
typedef struct {
    uint32_t magic, version, headerBytes, width, height, stride, payloadBytes, scene;
    uint64_t sequence, hostNS;
} OCFrontHeader;
typedef struct { OCFrontHeader header; uint8_t raw[OCFrontBytes]; } OCFrontPacket;
#if defined(__cplusplus)
static_assert(sizeof(OCFrontHeader)==48 && sizeof(OCFrontPacket)==399408,"front ABI layout");
#else
_Static_assert(sizeof(OCFrontHeader)==48 && sizeof(OCFrontPacket)==399408,"front ABI layout");
#endif

static inline bool oc_front_valid(const OCFrontPacket *p,size_t n,uint64_t now,
                                  uint64_t lastSequence,uint64_t lastNS) {
    if (!p || n!=sizeof(*p)) return false;
    const OCFrontHeader *h=&p->header;
    return h->magic==OC_FRONT_MAGIC && h->version==OC_FRONT_VERSION && h->headerBytes==sizeof(*h) &&
           h->width==OCFrontWidth && h->height==OCFrontHeight && h->stride==OCFrontStride &&
           h->payloadBytes==OCFrontBytes && h->scene==1 && h->sequence>lastSequence &&
           h->hostNS>lastNS && h->hostNS<=INT64_MAX && h->hostNS<=now && now-h->hostNS<=3000000000ull;
}
