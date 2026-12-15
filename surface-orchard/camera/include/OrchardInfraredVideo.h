/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include "OrchardFrontVideo.h"
#include "oc_isp.h"

/* A single passive exposure. Not interchangeable with RGB or test bars. */
#define OC_IR_MAGIC 0x3152494fu
#define OC_IR_VERSION 1u
enum { OCIRConnection=2, OCIRReadPreview=4 };
typedef struct { OCFrontHeader header; uint8_t raw[OCIRBytes]; } OCInfraredPacket;

static inline bool oc_ir_preview_valid(const OCInfraredPacket *p,size_t n,uint64_t now)
{
    if (!p || n!=sizeof(*p)) return false;
    const OCFrontHeader *h=&p->header;
    if (h->magic!=OC_IR_MAGIC || h->version!=OC_IR_VERSION || h->headerBytes!=sizeof(*h) ||
        h->width!=OCIRWidth || h->height!=OCIRHeight || h->stride!=OCIRStride ||
        h->payloadBytes!=OCIRBytes || h->scene!=1 || !h->sequence || !h->hostNS ||
        h->hostNS>INT64_MAX || h->hostNS>now || now-h->hostNS>=1000000000ull) return false;
    uint8_t payload=0;
    for (unsigned y=0;y<OCIRHeight;++y) {
        const uint8_t *row=p->raw+y*OCIRStride;
        for (unsigned x=0;x<25;++x)
            if (row[x*32+31]&0xfc) return false;
        if (row[818]&0xc0) return false;
        for (unsigned i=819;i<OCIRStride;++i) if (row[i]) return false;
        for (unsigned i=0;i<819;++i) payload|=row[i];
    }
    return payload!=0;
}
