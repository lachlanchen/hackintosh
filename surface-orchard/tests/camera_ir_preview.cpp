// SPDX-License-Identifier: GPL-2.0-only
#include "InfraredPreview.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>

using namespace orchard::infrared;

static void permissions() {
    Preview blank;
    assert(!blank.deadline() && !blank.arm(10) && !blank.take(10) && !blank.pattern(0));
    assert(!blank.pattern(UINT64_MAX) && !blank.pattern(UINT64_MAX-59999999));
    for (unsigned i=0;i<5;++i) {
        Preview grant;
        assert(grant.pattern(10) && !grant.pattern(11) && !grant.arm(9));
        assert(grant.arm(12) && !grant.arm(13));
        assert(grant.deadline()==30000012);
        if (i==0) assert(grant.take(30000011));
        if (i==1) assert(!grant.take(30000012));
        if (i==2) assert(!grant.take(11));
        if (i==3) grant.cancel();
        if (i==4) assert(grant.take(12));
        assert(!grant.deadline() && !grant.take(13) && !grant.arm(14) && !grant.pattern(15));
    }
    Preview expires;
    assert(expires.pattern(1) && expires.arm(59999999) && expires.deadline()==60000001);
    assert(!expires.take(60000001) && !expires.deadline());
    Preview late;
    assert(late.pattern(1) && !late.arm(60000001));
}

int main() {
    permissions();
    static OCInfraredPacket packet;
    static uint8_t raw[OCIRBytes];
    assert(!stage(packet,raw,sizeof(raw),1,5));
    for (unsigned y=0;y<OCIRHeight;++y) {
        auto p=raw+y*OCIRStride;
        for (unsigned x=0;x<25;++x) p[32*x+31]=0xfc;
        p[818]=0xc0;
        std::memset(p+819,0xff,OCIRStride-819);
    }
    assert(!stage(packet,raw,sizeof(raw),1,5)); // padding alone is not an image
    std::memset(raw,255,sizeof(raw));
    assert(!stage(packet,raw,sizeof(raw)-1,1,5));
    assert(!stage(packet,raw,sizeof(raw),0,5));
    assert(!stage(packet,raw,sizeof(raw),1,UINT64_MAX));
    assert(stage(packet,raw,sizeof(raw),1,5));
    assert(oc_ir_preview_valid(&packet,sizeof(packet),1000004999));
    assert(!oc_ir_preview_valid(&packet,sizeof(packet),1000005000));
    assert(!oc_ir_preview_valid(&packet,sizeof(packet),4999));
    assert(!oc_ir_preview_valid(&packet,sizeof(packet)-1,5000));
    for (unsigned y=0;y<OCIRHeight;++y) {
        const auto p=packet.raw+y*OCIRStride;
        for (unsigned x=0;x<OCIRStride;++x)
            assert(p[x]==(x>818 ? 0 : x==818 ? 63 : (x%32)==31 ? 3 : 255));
    }
    packet.raw[OCIRBytes-1]=1;
    assert(!oc_ir_preview_valid(&packet,sizeof(packet),5000));
    packet.raw[OCIRBytes-1]=0;
    packet.header.magic=OC_FRONT_MAGIC;
    assert(!oc_ir_preview_valid(&packet,sizeof(packet),5000));
    std::puts("Passive IR ticket lifetime, padding, fresh frame and separate ABI passed.");
}
