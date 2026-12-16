// SPDX-License-Identifier: MIT
#include "../fusion/DomainLease.hpp"
#include <atomic>
#include <cassert>
#include <cstdio>
#include <initializer_list>
#include <thread>

struct Mapper {
    std::atomic<unsigned> refs{1};
    std::atomic<uint64_t> registration{0};
    orchard::DomainLease<Mapper> *retireOnRetain=nullptr;
    void retain() {
        ++refs;
        if (retireOnRetain) retireOnRetain->retire();
    }
    void release() { assert(refs.fetch_sub(1)>1); }
    uint64_t getRegistryEntryID() { return registration.load(); }
};

int main() {
    using Hold=orchard::DomainLease<Mapper>;
    for (uint64_t id:{0u,123u}) {
        Mapper a,b;
        a.registration=b.registration=id;
        Hold hold;
        assert(!hold.live() && !hold.same(a) && !hold.records(id));
        assert(hold.acquire(a) && a.refs==2 && hold.same(a) && !hold.same(b));
        assert(hold.records(id) && !hold.records(id+1));
        assert(!hold.acquire(b) && b.refs==1 && !hold.acquire(a));
        ++a.registration;
        assert(!hold.same(a));
        hold.retire();
        hold.retire();
        assert(a.refs==1 && !hold.live() && !hold.same(a) && !hold.records(id) && !hold.acquire(b));
        Hold between;
        a.retireOnRetain=&between;
        assert(!between.acquire(a) && a.refs==1 && !between.live());
        a.retireOnRetain=nullptr;
        for (unsigned i=0;i<512;++i) {
            Hold race;
            std::atomic<unsigned> ready{0};
            auto wait=[&] {
                ++ready;
                while (ready!=3) std::this_thread::yield();
            };
            bool won=false;
            std::thread worker([&] { wait(); won=race.acquire(a); });
            std::thread removal([&] { wait(); race.retire(); });
            wait();
            const bool other=race.acquire(b);
            worker.join(); removal.join();
            assert(!(won && other) && !race.live() && !race.same(a) && !race.same(b));
            assert(!race.acquire(a) && a.refs==1 && b.refs==1);
        }
    }
    std::puts("Domain lease: retirement during retain and 1024 competing claims and retirements. Host only.");
}
