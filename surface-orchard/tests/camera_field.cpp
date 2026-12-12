#include "FrontField.hpp"
#include <cassert>
#include <cstdio>
#include <initializer_list>
#include <ctime>
using namespace orchard;
static uint8_t input[960*1664];
static OCFrontPacket frame;

static unsigned pixel(unsigned x,unsigned y) {
    return (x&1)*256+(y&1)*512+(x/4+y/4)%240+2*((x/2)%2)+4*((y/2)%2);
}
int main() {
    for (auto mode:{Field::standard,Field::wide,Field::full}) {
        auto win=window(mode);
        assert(win.x+win.w/2==1312 && win.y+win.h/2==978);
        assert((win.x|win.y)%2==0);
#ifdef ORCHARD_NATIVE_FIELD
        unsigned factor=mode==Field::full?4:mode==Field::wide?2:1;
        assert(!win.bin && win.width()==640*factor && win.height()==480*factor);
#else
        assert(win.width()==(mode==Field::full?1280u:640u));
        assert(win.height()==(mode==Field::full?960u:480u));
#endif
    }
    for (unsigned y=0;y<960;++y) for (unsigned x=0;x<1280;++x) {
        unsigned sample=pixel(x,y);
        unsigned base=y*1664+(x/25)*32;
        for (unsigned bit=0;bit<10;++bit) {
            unsigned k=(x%25)*10+bit;
            if (sample&(1u<<bit)) input[base+k/8]|=1u<<(k%8);
        }
    }
    assert(!downsample(input,sizeof(input)-1,1664,frame,1,1));
    assert(!downsample(input,sizeof(input),832,frame,1,1));
    assert(downsample(input,sizeof(input),1664,frame,1,1));
    assert(oc_front_valid(&frame,sizeof(frame),1000,0,0));
    for (unsigned y=0;y<480;++y) for (unsigned x=0;x<640;++x) {
        unsigned expected=pixel(2*x-(x&1),2*y-(y&1))+3;
        assert(oc_bar_sample(frame.raw+y*832,x)==expected);
    }
    puts("Front field: all 307200 Bayer values matched; no centre crop.");
#ifdef ORCHARD_NATIVE_FIELD
    static uint8_t data[4][480*3328];
    const uint8_t *parts[4]={data[0],data[1],data[2],nullptr};
    assert(!reduceFull(parts,sizeof(data),3328,frame,1,1));
    parts[3]=data[3];
    assert(!reduceFull(parts,sizeof(data)-1,3328,frame,1,1));
    assert(!reduceFull(parts,sizeof(data),1664,frame,1,1));
    for (unsigned y=0;y<1920;++y) for (unsigned x=0;x<2560;++x) {
        unsigned sample=pixel(x,y);
        unsigned base=(y%480)*3328+(x/25)*32;
        for (unsigned bit=0;bit<10;++bit) {
            unsigned k=(x%25)*10+bit;
            if (sample&(1u<<bit)) data[y/480][base+k/8]|=1u<<(k%8);
        }
    }
    auto start=clock();
    for (unsigned n=1;n<=8;++n) {
        assert(reduceFull(parts,sizeof(data),3328,frame,n,n));
        assert(oc_front_valid(&frame,sizeof(frame),n*1000,n-1,(n-1)*1000));
    }
    printf("Full-field CPU conversion (synthetic): %.2f ms/frame\n",125.0*(clock()-start)/CLOCKS_PER_SEC);
    for (unsigned y=0;y<480;++y) for (unsigned x=0;x<640;++x) {
        unsigned sum=0;
        for (unsigned i=0;i<4;++i) for (unsigned j=0;j<4;++j)
            sum+=pixel(8*(x/2)+(x%2)+2*i,8*(y/2)+(y%2)+2*j);
        assert(oc_bar_sample(frame.raw+y*832,x)==(sum+8)/16);
    }
    puts("Native input: four bands matched all output pixels, including all three seams.");
#endif
}
