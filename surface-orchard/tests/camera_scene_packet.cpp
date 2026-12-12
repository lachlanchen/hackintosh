#include "FrontScenePacket.hpp"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstring>

int main() {
    static OCFrontPacket out;
    static std::array<uint8_t,OCFrontBytes> raw;
    for (size_t i=0;i<raw.size();++i) raw[i]=static_cast<uint8_t>((i>>8)^i);
    auto stage=[&](unsigned w,unsigned h,unsigned bpl,size_t n,uint64_t seq,uint64_t t) {
        return frontScenePacket(out,raw.data(),w,h,bpl,n,seq,t);
    };
    assert(!frontScenePacket(out,nullptr,640,480,832,399360,1,1));
    assert(!stage(639,480,832,399360,1,1) && !stage(640,479,832,399360,1,1));
    assert(!stage(640,480,831,399360,1,1) && !stage(640,480,832,144,1,1));
    assert(!stage(640,480,832,399361,1,1) && !stage(640,480,832,399360,0,1));
    assert(!stage(640,480,832,399360,1,0) && !stage(640,480,832,399360,1,UINT64_MAX));
    assert(!out.header.magic && std::all_of(std::begin(out.raw),std::end(out.raw),[](uint8_t x){return x==0;}));
    assert(stage(640,480,832,399360,7,123456789));
    assert(oc_front_valid(&out,sizeof(out),123456789001,6,123456788999));
    assert(!oc_front_valid(&out,sizeof(out),123456789001,7,123456788999));
    assert(!std::memcmp(raw.data(),out.raw,raw.size()));
    assert(frontHasPayload(out));
    std::memset(out.raw,0,sizeof(out.raw));
    assert(!frontHasPayload(out));
    out.raw[31]=0xfc;
    out.raw[25*32+18]=0xc0;
    out.raw[OCFrontBytes-1]=255;
    assert(!frontHasPayload(out));
    out.raw[OCFrontBytes-32+18]=0x20;
    assert(frontHasPayload(out));
    out.raw[OCFrontBytes-32+18]=0;
    out.raw[31]=2;
    assert(frontHasPayload(out));
}
