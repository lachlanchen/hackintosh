#pragma once
#include "OrchardFrontVideo.h"

// Optional, fixed-size extension of the original single-image interface.
enum { OCFrontReadBurst=1, OCFrontCount=4, OCFrontRate=8 };
typedef struct { OCFrontPacket frames[OCFrontCount]; } OCFrontBurst;

static inline bool oc_front_burst_valid(const OCFrontBurst *batch,size_t n,uint64_t now) {
    if (!batch || n!=sizeof(*batch)) return false;
    uint64_t seq=0, ns=0;
    for (unsigned i=0;i<OCFrontCount;++i) {
        const OCFrontPacket *p=&batch->frames[i];
        if (!oc_front_valid(p,sizeof(*p),now,seq,ns) || (i && p->header.sequence!=seq+1)) return false;
        seq=p->header.sequence; ns=p->header.hostNS;
    }
    return true;
}
