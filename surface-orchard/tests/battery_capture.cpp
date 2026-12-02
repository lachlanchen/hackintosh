#include "../battery/PackCapture.hpp"
#include <cassert>
#include <cstring>
#include <initializer_list>
#include <thread>
using namespace orchard_battery;
struct Fixture {
    Capture c{};
    uint8_t bytes[119]{};
    size_t len=0;
    void field(unsigned off,uint32_t v) {
        for (unsigned i=0;i<4;++i) bytes[off+i]=uint8_t(v>>(i*8));
    }
    void prepare(bool present=true) {
        std::memset(bytes,0,sizeof(bytes));
        auto q=c.query();
        c.pending=uint16_t(0x1200+c.pos);
        if (q.cmd==sta) { len=4; field(0,present?0x1f:0xf); }
        if (q.cmd==bix) {
            len=119; field(1,q.pack==2); field(5,3000); field(9,2500); field(17,7500); field(29,200);
        }
        if (q.cmd==bst) { len=16; field(0,2); field(4,60); field(8,500); field(12,7600); }
    }
    Result feed() {
        auto q=c.query();
        return c.receive(c.pending,0x80,2,0,1,q.pack,q.cmd,bytes,len);
    }
};
int main() {
    uint16_t counter=31, ids[4][1000];
    std::thread threads[4];
    for (unsigned t=0;t<4;++t) threads[t]=std::thread([&,t]{
        for (auto &v:ids[t]) v=nextID(counter,32,4031);
    });
    for (auto &t:threads) t.join();
    bool used[4000]{};
    for (auto &row:ids) for (auto v:row) {
        assert(v>=32 && v<=4031 && !used[v-32]); used[v-32]=true;
    }
    assert(nextID(counter,32,4031)==32);
    for (unsigned mask=0;mask<4;++mask) {
        Fixture f; f.c.begin(); unsigned count=0;
        while (f.c.active) {
            auto q=f.c.query(); f.prepare(mask & (1u<<(q.pack-1))); ++count;
            assert(f.c.receive(0x42,0x80,2,0,1,q.pack,q.cmd,nullptr,0)==Result::ignored);
            auto r=f.feed(); assert(r==(f.c.active?Result::next:Result::done));
        }
        assert(count==4+2*((mask&1)+((mask>>1)&1)));
        for (unsigned i=0;i<2;++i) {
            const auto &p=f.c.packs[i]; assert(p.present==bool(mask & (1u<<i)));
            if (p.present) assert(p.design==3000 && p.full==2500 && p.now==500 && p.unit==i && p.cycles==200);
        }
    }
    for (unsigned stop=0;stop<8;++stop) {
        for (int delta : {-1,1}) {
            Fixture f; f.c.begin();
            while (f.c.pos<stop) { f.prepare(); assert(f.feed()==Result::next); }
            f.prepare(); f.len+=delta; assert(f.feed()==Result::invalid && !f.c.active);
        }
    }
    Fixture f; f.c.begin(); f.prepare();
    assert(f.c.receive(f.c.pending,0x80,2,0,2,1,sta,f.bytes,4)==Result::invalid);
    for (unsigned bad=0;bad<5;++bad) {
        f.c.begin(); f.prepare();
        assert(f.c.receive(f.c.pending,bad==0?0:0x80,bad==1?1:2,bad==2?1:0,1,
                           bad==3?2:1,bad==4?bix:sta,f.bytes,4)==Result::invalid);
    }
    f.c.begin(); f.prepare(); assert(f.feed()==Result::next); f.prepare(); f.field(9,unknown);
    assert(f.feed()==Result::invalid);
    for (unsigned bad=0;bad<3;++bad) {
        f.c.begin(); f.prepare(); assert(f.feed()==Result::next); f.prepare();
        if (bad==0) f.bytes[0]=1;
        if (bad==1) f.field(1,2);
        if (bad==2) { f.field(1,1); f.field(17,unknown); }
        assert(f.feed()==Result::invalid);
    }
    f.c.begin(); while(f.c.pos<2) { f.prepare(); assert(f.feed()==Result::next); }
    f.prepare(); f.field(8,unknown); assert(f.feed()==Result::invalid);
    f.c.begin(); while(f.c.pos<7) { f.prepare(); assert(f.feed()==Result::next); }
    f.prepare(false); assert(f.feed()==Result::invalid);
}
