// SPDX-License-Identifier: GPL-2.0-only
#include "../radio/fusion/RadioPhase.hpp"
#include <atomic>
#include <cassert>
#include <thread>
#include <cstdio>
#include <initializer_list>

using orchard::fusion::RadioPhase;
int main() {
    for (uint64_t id : {0u, 2u}) {
        RadioPhase p;
        assert(!p.mapped(1,id,false) && p.begin() && p.finish(1,id));
        assert(p.mapped(1,id,false) && !p.mapped(1,id,true));
        assert(!p.mapped(2,id,false) && !p.mapped(1,3,false));
        assert(p.claimMapped(1,id) && !p.mapped(1,id,false) && p.mapped(1,id,true));
        assert(!p.mapped(2,id,true) && !p.mapped(1,3,true));
        p.invalidate();
        assert(!p.mapped(1,id,true));
    }
    for (unsigned i=0;i<12;++i) {
        RadioPhase p;
        assert(!p.attach(1,2) && !p.finish(1,2));
        if (!i) p.invalidate();
        assert(p.begin()==bool(i) && !p.begin());
        if (i==1) p.invalidate();
        const bool ok=i>=5;
        assert(p.finish(i==2 ? 0 : 1,i==3 ? 1 : i==4 ? UINT64_MAX : i==5 ? 0 : 2)==ok);
        assert(!p.finish(1,2));
        if (i==6) p.invalidate();
        assert(p.claimMapped(i==7 ? 9 : 1,i==5 || i==8 ? 0 : i==9 ? 4 : 2)==(i==5 || i>9));
        assert(p.mapped(1,i==5 ? 0 : 2,true)==(i==5 || i>9));
        assert(!p.attach(1,2));
        p.invalidate();
        assert(!p.live() && !p.begin() && !p.finish(1,2) && !p.attach(1,2));
    }
    for (unsigned i=0;i!=64;++i) {
        RadioPhase p;
        std::atomic<unsigned> owners{0};
        auto check=[&] { if (p.begin()) { ++owners; assert(p.finish(3,4)); } };
        std::thread first(check);
        check();
        first.join();
        assert(owners==1);
        auto handoff=[&] { if (i%2 ? p.claimMapped(3,4) : p.attach(3,4)) ++owners; };
        std::thread second(handoff);
        handoff();
        second.join();
        assert(owners==2);
        assert(p.mapped(3,4,true)==bool(i%2));
        assert(!p.claimMapped(3,4));
        RadioPhase bad;
        assert(bad.begin() && bad.finish(3,4));
        assert(!bad.claimMapped(i%2 ? 5 : 3,i%2 ? 4 : 5));
        assert(!bad.live() && !bad.claimMapped(3,4) && !bad.mapped(3,4,true));
    }
    puts("Combined radio: lifecycle, endpoint, mapper and exclusive handoff passed.");
}
