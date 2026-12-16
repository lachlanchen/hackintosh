// SPDX-License-Identifier: GPL-2.0-only
#include <atomic>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <thread>
#include "PeerGroups.h"

static orchard_groups groups(unsigned count,uint64_t serial)
{
    orchard_groups s{};
    for (unsigned i=count;i>0;--i) {
        uint8_t mac[]{0x33,0x33,uint8_t(serial>>16),uint8_t(serial>>8),uint8_t(serial),uint8_t(i)};
        assert(orchard_group_record(&s,mac));
        assert(orchard_group_record(&s,mac));
    }
    assert(s.count==count && orchard_groups_valid(&s));
    return s;
}

static void membership()
{
    orchard_group_queue q{};
    const uint8_t mdns[]={0x33,0x33,0,0,0,0xfb},unicast[]={2,0,0,0,0,1},other[]={1,0,94,0,0,251};
    for (unsigned count=0;count<=OrchardGroupLimit;++count) {
        auto s=groups(count,0);
        const auto rev=orchard_group_notice(&q);
        assert(!orchard_group_admits(&q,mdns) && !orchard_group_record(&s,unicast));
        assert(orchard_group_record(&s,other) && s.count==count);
        assert(bool(orchard_group_record(&s,mdns))==(count<OrchardGroupLimit));
        assert(orchard_group_post(&q,rev,&s) && !orchard_group_post(&q,rev,&s));
        assert(!orchard_group_admits(&q,mdns));
        assert(orchard_group_take(&q,rev-1,&q.applied));
        assert(!orchard_group_take(&q,rev,&q.applied));
        assert(bool(orchard_group_admits(&q,mdns))==(count<OrchardGroupLimit));
        assert(!orchard_group_admits(&q,unicast) && !orchard_group_admits(&q,other));
        for (unsigned i=0;i<sizeof(s.mac);++i) {
            auto bad=s;
            bad.mac[i/6][i%6]^=0x80;
            if ((i%6)<2 || i>=s.count*6) assert(!orchard_groups_valid(&bad));
        }
    }
    auto bad=groups(2,3);
    std::memcpy(bad.mac[1],bad.mac[0],6);
    assert(!orchard_groups_valid(&bad));
    bad.count=33;
    assert(!orchard_groups_valid(&bad) && !orchard_group_record(&bad,mdns));
    q.latest=UINT64_MAX-2;
    assert(orchard_group_notice(&q)==UINT64_MAX-1 && !orchard_group_notice(&q));
    assert(q.latest==UINT64_MAX && !orchard_group_notice(&q));
}

static void race()
{
    orchard_group_queue q{};
    std::atomic<bool> start{false};
    std::atomic<unsigned> finished{0};
    auto producer=[&] {
        while (!start.load()) std::this_thread::yield();
        for (unsigned i=0;i<8192;++i) {
            auto serial=orchard_group_notice(&q);
            assert(serial);
            auto s=groups(serial%33,serial);
            orchard_group_post(&q,serial,&s);
        }
        ++finished;
    };
    std::thread a(producer),b(producer);
    start=true;
    while (finished.load()!=2) {
        orchard_group_snapshot next{};
        if (!orchard_group_take(&q,q.applied.revision,&next)) continue;
        const auto expected=groups(next.revision%33,next.revision);
        assert(!std::memcmp(&next.entries,&expected,sizeof(expected)));
        q.applied=next;
    }
    a.join();
    b.join();
    const auto serial=orchard_group_notice(&q);
    const auto last=groups(1,serial);
    assert(serial==16385 && orchard_group_post(&q,serial,&last));
    assert(orchard_group_take(&q,q.applied.revision,&q.applied));
    assert(orchard_group_admits(&q,last.mac[0]));
    const auto stale=orchard_group_notice(&q);
    assert(!orchard_group_admits(&q,last.mac[0]));
    orchard_group_close(&q);
    assert(!orchard_group_post(&q,stale,&last) && !orchard_group_notice(&q));
    assert(!orchard_group_take(&q,0,&q.applied) && !orchard_group_admits(&q,last.mac[0]));
}

int main()
{
    membership();
    race();
    std::puts("Peer groups: 33 list lengths, ordering, overflow, stale removal and 16384 concurrent attempts.");
}
