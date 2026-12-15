// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "OrchardInfraredVideo.h"

namespace orchard::infrared {
// All transitions are serialized by the camera lock. A failed open or
// acquisition does not renew the previous white-indicator and pattern check.
class Preview {
    uint64_t verified=0, authorized=0;
    bool consumed=false;
public:
    bool pattern(uint64_t now) {
        if (!now || now>UINT64_MAX-60000000 || verified || consumed) return false;
        verified=now;
        return true;
    }
    bool arm(uint64_t now) {
        if (!verified || authorized || consumed || now<verified || now-verified>=60000000 ||
            now>UINT64_MAX-30000000) return false;
        authorized=now;
        return true;
    }
    uint64_t deadline() const {
        if (!verified || !authorized || consumed) return 0;
        const auto afterPattern=verified+60000000, afterArm=authorized+30000000;
        return afterPattern<afterArm ? afterPattern : afterArm;
    }
    bool take(uint64_t now) {
        const bool ok=now>=authorized && now<deadline();
        cancel();
        return ok;
    }
    void cancel() { if (verified) consumed=true; authorized=verified=0; }
};

inline bool stage(OCInfraredPacket &packet,const uint8_t *source,size_t len,uint64_t seq,uint64_t timeUS)
{
    static_assert(OCIRWidth==25*25+15 && OCIRStride==26*32 && sizeof(OCInfraredPacket)==399408);
    if (!source || len!=OCIRBytes || !seq || !timeUS || timeUS>INT64_MAX/1000) return false;
    // No row padding or unused bits from the receiver may cross the kernel boundary.
    for (unsigned y=0;y<OCIRHeight;++y) {
        uint8_t *line=packet.raw+y*OCIRStride;
        __builtin_memcpy(line,source+y*OCIRStride,819);
        for (unsigned block=0;block<25;++block) line[32*block+31]&=3;
        line[818]&=0x3f;
        __builtin_memset(line+819,0,OCIRStride-819);
    }
    packet.header={OC_IR_MAGIC,OC_IR_VERSION,sizeof(OCFrontHeader),OCIRWidth,OCIRHeight,OCIRStride,
                   OCIRBytes,1,seq,timeUS*1000};
    return oc_ir_preview_valid(&packet,sizeof(packet),timeUS*1000);
}
}
