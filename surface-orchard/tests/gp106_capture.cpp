// SPDX-License-Identifier: MIT
#include "../gpu/gp106/BoardCapture.hpp"
#include <atomic>
#include <cassert>
#include <thread>
using namespace orchard::pascal::frame;

struct Image {
    std::atomic<int> live{1};
    void retain() { assert(live.fetch_add(1)>0); }
    void release() { assert(live.fetch_sub(1)>0); }
};
using Slot=CapturedBoard<Image>;

int main() {
    struct Sizes {
        uint32_t shape=0x10000006,product=0x1c00,infoDevice=0x10000,init=0x3f0059,combined=0;
    } size;
    const char *name="extension-version-match";
    auto accepts=[&](Sizes s) { return captureMatch(0x90000,name,0x1b909c,s); };
    assert(accepts(size));
    assert(!captureMatch(0x80000,name,0x1b909c,size));
    assert(!captureMatch(0x90000,nullptr,0x1b909c,size));
    assert(!captureMatch(0x90000,"extension-unverified",0x1b909c,size));
    for (unsigned bit=1;bit;bit<<=1) {
        assert(!captureMatch(0x90000,name,0x1b909c^bit,size));
        for (auto field : {&Sizes::product,&Sizes::infoDevice,&Sizes::init,&Sizes::combined}) {
            Sizes wrong=size;
            wrong.*field^=bit;
            assert(!accepts(wrong));
        }
        Sizes wrong=size;
        wrong.shape^=bit;
        assert(accepts(wrong)==bool(bit&0xf0));
    }
    size.shape|=1u<<25;
    size.combined=size.init;
    assert(accepts(size));
    size.combined++;
    assert(!accepts(size));

    Image data;
    int task,other;
    Slot s;
    assert(!s.publish(nullptr,&task,42,1));
    assert(!s.publish(&data,nullptr,42,1));
    assert(!s.publish(&data,&task,0,1));
    assert(!s.publish(&data,&task,42,0));
    assert(s.publish(&data,&task,42,1) && data.live==2);
    assert(!s.publish(&data,&task,42,1));
    assert(!s.take(false,&task,42,2));
    assert(!s.take(true,&other,42,2));
    assert(!s.take(true,&task,43,2));
    assert(s.take(true,&task,42,10000000000ULL)==&data);
    assert(!s.take(true,&task,42,10000000000ULL));
    s.cancel();
    assert(data.live==2);
    data.release();
    for (auto t : {0ULL,10000000001ULL}) {
        Slot expired;
        assert(expired.publish(&data,&task,42,1));
        assert(!expired.take(true,&task,42,t));
        assert(!expired.take(true,&task,42,1));
        assert(data.live==1);
    }
    for (int i=0;i<128;++i) {
        Slot race;
        std::atomic<unsigned> claims{0};
        auto claim=[&] {
            if (auto *v=race.take(true,&task,42,2)) {
                assert(v==&data);
                ++claims;
                v->release();
            }
        };
        auto writer=[&] { race.publish(&data,&task,42,1); };
        if (i%2) writer();
        std::thread first(claim), second(claim), cancel([&] { race.cancel(); });
        writer();
        first.join(); second.join(); cancel.join();
        assert(claims<=1 && data.live==1 && !race.take(true,&task,42,2));
        race.cancel();
        assert(!race.publish(&data,&task,42,3) && data.live==1);
    }
    data.release();
}
