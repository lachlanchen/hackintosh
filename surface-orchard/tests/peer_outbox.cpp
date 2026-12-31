// SPDX-License-Identifier: GPL-2.0-only
#include "PeerOutbox.h"
#include <atomic>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <thread>

namespace {
struct Pair {
    orchard_peer_registration r{{1,3},4,7,8,10,11,{{2,1},{2,2}},{2,3},44};
    orchard_publication p{};
    orchard_outbox q{};
    Pair() {
        p.registration=r;
        p.state=OrchardReplyReady;
        p.serial=1;
        p.policy=2;
        p.revision=3;
        p.observed_ns=p.last_ns=12;
        p.until_ns=100;
    }
    uint8_t *begin(unsigned n=OrchardOutMin) {
        auto *b=orchard_out_begin(&q,&p,&r,13,n);
        if (b) {
            std::memset(b,0x5a,n);
            std::memcpy(b+6,r.local[1],6);
            b[12]=0x86;
            b[13]=0xdd;
        }
        return b;
    }
    bool commit(bool copied=true) { return orchard_out_commit(&q,&p,&r,14,copied); }
    void clean(unsigned expected=OrchardOutEmpty) const {
        assert(q.state==expected);
        const auto *b=reinterpret_cast<const uint8_t *>(&q.frame);
        for (unsigned i=0;i<sizeof(q.frame);++i) assert(!b[i]);
#ifdef ORCHARD_PEER_BURST
        assert(!q.next.count && !q.posting && !q.producer && !q.sequence && !q.mapped);
        for (auto byte:q.next.bytes) assert(!byte);
#endif
    }
};

void stale(unsigned kind,bool queued) {
    Pair a;
    auto &p=a.p;
    assert(a.begin());
    if (queued) assert(a.commit());
    switch (kind) {
    case 0: ++p.serial; break;
    case 1: ++p.revision; break;
    case 2: ++p.policy; break;
    case 3: --p.until_ns; break;
    case 4: p.last_ns=16; break;
    case 5: p.until_ns=13; break;
    case 6: ++p.registration.association; break;
    case 7: ++p.registration.sampled_ns; break;
    case 8: ++p.registration.bssid[3]; break;
    case 9: ++p.registration.local[1][3]; break;
    case 10: p.registration.epoch[0]+=2; break;
    case 11: ++p.registration.probe; break;
    case 12: ++p.registration.channel; break;
    case 13: ++p.registration.adapter; break;
    case 14: orchard_withdraw(&p); break;
    case 15: assert(orchard_reply_take(&p)); break;
    case 16: ++a.r.probe; p.registration=a.r; break;
    default: assert(false);
    }
    if (queued) {
        assert(orchard_out_move(&a.q,OrchardOutReady,OrchardOutReading));
        assert(!orchard_out_current(&a.q,OrchardOutReading,&p,&a.r,15));
        orchard_out_drop(&a.q,OrchardOutReading);
    } else assert(!a.commit());
    if (kind==15) orchard_reply_drop(&p);
    a.clean();
}

#ifdef ORCHARD_PEER_BURST
void failedAppend(unsigned kind) {
    Pair a;
    assert(a.begin() && a.commit());
    assert(!orchard_append_begin(&a.q,&a.p,&a.r,15,OrchardOutMax+1));
    assert(!orchard_append_begin(&a.q,&a.p,&a.r,15,OrchardOutMin-1));
    auto *data=orchard_append_begin(&a.q,&a.p,&a.r,15,OrchardOutMin);
    assert(data && !a.begin());
    std::memcpy(data,a.q.frame.bytes,OrchardOutMin);
    if (kind) data[17]^=1;
    switch (kind) {
    case 0: case 1: break; // duplicate or copy error
    case 2: ++a.p.revision; break;
    case 3: ++a.p.serial; break;
    case 4: ++a.r.association; break;
    case 5: ++a.p.registration.channel; break;
    case 6: ++a.p.registration.epoch[0]; break;
    case 7: data[12]=0; break;
    case 8: data[6]^=2; break;
    case 9: a.p.until_ns=15; break;
    case 10: orchard_withdraw(&a.p); break;
    case 11: orchard_out_close(&a.q); break;
    default: assert(false);
    }
    assert(!orchard_append_commit(&a.q,&a.p,&a.r,16,kind!=1));
    if (kind==11) { a.clean(OrchardOutClosed); return; }
    assert(a.q.state==OrchardOutReady && !a.q.next.count);
    for (auto byte:a.q.next.bytes) assert(!byte);
    assert(a.q.frame.bytes[17]==0x5a && a.q.frame.count==OrchardOutMin);
    orchard_out_close(&a.q);
    a.clean(OrchardOutClosed);
}

void closeDuringAppend(unsigned turn) {
    Pair a;
    assert(a.begin() && a.commit());
    std::atomic<bool> go{false};
    std::thread close([&]{
        while (!go.load()) std::this_thread::yield();
        if (turn%3==1) std::this_thread::yield();
        orchard_out_close(&a.q);
    });
    if (turn%3==0) go.store(true);
    auto *data=orchard_append_begin(&a.q,&a.p,&a.r,15,OrchardOutMax);
    go.store(true);
    if (data) {
        std::memcpy(data,a.q.frame.bytes,OrchardOutMin);
        std::memset(data+OrchardOutMin,0xa5,OrchardOutMax-OrchardOutMin);
        if (turn%3==2) std::this_thread::yield();
        if (orchard_append_commit(&a.q,&a.p,&a.r,16,true) &&
            orchard_out_move(&a.q,OrchardOutReady,OrchardOutReading)) {
            assert(a.q.next.count==OrchardOutMax && a.q.next.bytes[OrchardOutMax-1]==0xa5);
            orchard_out_drop(&a.q,OrchardOutReading);
        }
    }
    close.join();
    a.clean(OrchardOutClosed);
}
#endif

void compete(unsigned kind) {
    Pair a;
    std::atomic<unsigned> ready{0},wins{0};
    auto barrier=[&] {
        ++ready;
        while (ready.load()!=3) std::this_thread::yield();
    };
    auto send=[&] {
        barrier();
        if (a.begin(OrchardOutMax) && a.commit()) ++wins;
    };
    auto receive=[&] {
        barrier();
        if (orchard_out_move(&a.q,OrchardOutReady,OrchardOutReading)) {
            if (orchard_out_current(&a.q,OrchardOutReading,&a.p,&a.r,15)) {
                assert(a.q.frame.count==OrchardOutMax && a.q.frame.bytes[OrchardOutMax-1]==0x5a);
                ++wins;
            }
            orchard_out_drop(&a.q,OrchardOutReading);
        }
    };
    if (kind==2) assert(a.begin(OrchardOutMax) && a.commit());
    auto actor=[&] { if (kind==2) receive(); else send(); };
    std::thread first(actor),second(actor);
    barrier();
    if (kind) orchard_out_close(&a.q);
    first.join();
    second.join();
    assert(wins<=1 && (kind || wins==1));
    orchard_out_close(&a.q);
    a.clean(OrchardOutClosed);
    assert(!a.begin());
}

#ifdef ORCHARD_PEER_TX_YIELD
void closingWhileDeferred(unsigned turn) {
    Pair a;
    assert(a.begin(OrchardOutMax) && a.commit());
    assert(orchard_out_move(&a.q,OrchardOutReady,OrchardOutReading));
    std::atomic<bool> ready{false};
    std::thread closer([&] {
        while (!ready.load()) std::this_thread::yield();
        if (turn%3==1) std::this_thread::yield();
        orchard_out_close(&a.q);
    });
    ready.store(true);
    if (turn%3==2) std::this_thread::yield();
    // A close in Reading leaves the frame to its owner. In Ready, the
    // closer clears it instead. A second take may win before that close.
    a.q.frame.after_tx=129;
    if (!orchard_out_move(&a.q,OrchardOutReading,OrchardOutReady)) {
        orchard_out_drop(&a.q,OrchardOutReading);
    } else if (orchard_out_move(&a.q,OrchardOutReady,OrchardOutReading)) {
        assert(a.q.frame.after_tx==129 && a.q.frame.bytes[OrchardOutMax-1]==0x5a);
        orchard_out_drop(&a.q,OrchardOutReading);
    }
    closer.join();
    a.clean(OrchardOutClosed);
    assert(!a.begin());
}
#endif
}

int main() {
#ifdef ORCHARD_TX_RECEIPT_TURNS
    {
        Pair a;
        // A queued caller sampled time before the worker published.
        assert(!orchard_out_begin(&a.q,&a.p,&a.r,11,OrchardOutMin));
        a.clean();
        assert(a.p.state==OrchardReplyReady && a.p.last_ns==12 && a.p.until_ns==100);
        assert(a.begin() && a.commit());
        assert(orchard_out_move(&a.q,OrchardOutReady,OrchardOutReading));
        assert(orchard_out_current(&a.q,OrchardOutReading,&a.p,&a.r,15));
        orchard_out_drop(&a.q,OrchardOutReading);
        a.clean();
    }
    for (unsigned t:{0u,9u,101u}) {
        Pair a;
        assert(!orchard_out_begin(&a.q,&a.p,&a.r,t,OrchardOutMin));
        assert(a.p.state==OrchardReplyEmpty);
        a.clean();
    }
    {
        Pair a;
        orchard_peer_frame_copy rx{};
        assert(!orchard_frame_current(&rx,&a.p,&a.r,11,1));
        assert(!rx.serial && a.p.state==OrchardReplyEmpty);
    }
    {
        Pair a;
        assert(a.begin());
        assert(!orchard_out_commit(&a.q,&a.p,&a.r,11,true));
        assert(a.p.state==OrchardReplyEmpty);
        a.clean();
    }
#endif
#ifdef ORCHARD_PEER_BURST
    for (unsigned i=0;i<12;++i) failedAppend(i);
    for (unsigned i=0;i<384;++i) closeDuringAppend(i);
    std::puts("Peer burst: 12 append refusals and 384 append/close races.");
#endif
    for (unsigned kind=0;kind<17;++kind) {
        stale(kind,false);
        stale(kind,true);
    }
    for (unsigned kind=0;kind<4;++kind) {
        Pair a;
        assert(!a.begin(OrchardOutMin-1) && !a.begin(OrchardOutMax+1));
        auto *b=a.begin();
        assert(b && !a.begin());
        if (!kind) b[13]=0;
        if (kind==1) b[6]^=2;
        if (kind==2) orchard_out_close(&a.q);
        assert(!a.commit(kind!=3));
        a.clean(kind==2 ? OrchardOutClosed : OrchardOutEmpty);
    }
    for (unsigned i=0;i<384;++i) compete(i%3);
    std::puts("Peer output: 34 stale agreements, bounds, copy errors, 384 competing send/read/close cases.");
#ifdef ORCHARD_PEER_TX_YIELD
    for (unsigned i=0;i<512;++i) closingWhileDeferred(i);
    std::puts("Peer deferral: 512 competing requeue, retake and shutdown cases.");
#endif
}
