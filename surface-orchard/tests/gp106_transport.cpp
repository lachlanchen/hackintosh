// SPDX-License-Identifier: MIT
#include "../gpu/gp106/Sec2Transport.hpp"
#ifdef ORCHARD_SEC2_FECS
#include "../gpu/gp106/FecsExchange.hpp"
#endif
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "gp106_sec2_board.inc"
using namespace sec2fixture;

static bool run(Board &b,QueueTransport &t) {
    if (!t.begin(b.lease)) return false;
    for (unsigned i=0; i<5; ++i) if (!t.step()) return false;
    assert(t.state()==State::complete);
#ifdef ORCHARD_SEC2_FECS
    orchard::pascal::gr::fecs::Session s;
    if (!s.start(t,0)) return false;
    assert(t.state()==State::transferred && s.state()==decltype(s)::State::starting);
    assert(s.observe(b.now,0,1));
    orchard::pascal::gr::fecs::Request r{};
    assert(s.request(r) && r.ordinal==1 && r.method==0x21);
    const auto checks=b.checks;
    orchard::pascal::gr::fecs::Session retry;
    assert(!retry.start(t,0) && b.checks==checks && t.state()==State::transferred);
#endif
    assert(b.commands==2 && b.acks==3 && !b.target);
    assert(b.blocks==14+3*b.markers);
    return true;
}

static void stopped(Board &b,QueueTransport &t) {
    const auto operations=b.operations, checks=b.checks;
    assert(t.state()==State::isolated && !t.step() && !t.begin(b.lease));
    t.cancel();
    assert(b.operations==operations && b.checks==checks && t.state()==State::isolated);
}

// The completed operation may report success after synchronously closing
// the owner. No subsequent port check, write or handoff may take place.
static unsigned closeInside(uint32_t base) {
    Board good(base,36,40);
    good.immediate=true;
    QueueTransport expected(good);
    assert(run(good,expected) && good.callbacks==good.operations+good.checks);
    for (unsigned i=1;i<=good.callbacks;++i) for (bool reenter : {false,true}) {
        Board b(base,36,40);
        QueueTransport t(b);
        b.immediate=true;
        b.cancelTarget=&t;
        b.stopAt=i;
        b.recursive=reenter;
        if (i==1) {
            assert(!t.begin(b.lease) && b.callbacks==1);
            stopped(b,t);
            continue;
        }
        assert(!run(b,t) && b.callbacks==i);
        stopped(b,t);
    }
    return 2*good.callbacks;
}

static unsigned faults(uint32_t base,unsigned offset) {
    Board good(base,offset,40);
    good.immediate=true;
    QueueTransport expected(good);
    assert(run(good,expected) && good.operations<256);
    unsigned failures=0;
    for (unsigned i=1; i<=good.operations; ++i) {
        for (int kind=0; kind<(good.isRead[i] ? 4 : 3); ++kind) {
            Board b(base,offset,40);
            b.immediate=true;
            if (kind==3) b.change=i;
            else if (kind==2) b.timedOut=i;
            else {
                b.interrupt=i;
                b.after=kind==1;
            }
            QueueTransport t(b);
            assert(!run(b,t));
            stopped(b,t);
            if (kind!=3) assert(b.lost && b.operations==i);
            ++failures;
        }
    }
    for (unsigned i=1; i<=good.checks; ++i) {
        Board b(base,offset,40);
        b.immediate=true;
        b.revoke=i;
        QueueTransport t(b);
        assert(!run(b,t) && b.lost && b.checks==i);
        stopped(b,t);
        ++failures;
    }
    return failures;
}

static void delayed(uint32_t base,bool tailFirst) {
    Board b(base,36,40,true);
    QueueTransport t(b);
    b.message.head=b.message.tail;
    assert(t.begin(b.lease) && t.step() && t.state()==State::init && !b.acks);
    b.message.head+=32;
    assert(t.step() && b.acks==1 && t.step() && b.markers==1);
    for (unsigned i=0; i<2; ++i) {
        assert(t.state()==State::waiting && t.step());
        if (!i) {
            b.command.tail=base+cmd;
            assert(t.step() && t.state()==State::waiting);
        }
        if (tailFirst) b.command.tail=b.command.head;
        else b.respond();
        assert(t.step() && t.state()==State::waiting && b.acks==1+i);
        if (tailFirst) b.respond();
        else b.command.tail=b.command.head;
        assert(t.step() && b.acks==2+i && b.message.tail==base+msg+16*(i+1));
        if (!i) assert(t.state()==State::send && t.step());
    }
    assert(t.state()==State::complete);
}

static void invalid(uint32_t base) {
    for (unsigned i=0; i<15; ++i) {
        Board b(base,36,40);
        Lease l=b.lease;
        switch (i) {
        case 0: l.ticket=0; break;
        case 1: l.authenticatedAt.us=0; break;
        case 2: l.authenticatedAt.generation=0; break;
        case 3: l.authenticatedAt.us=UINT64_MAX-QueueTransport::totalUs+1; break;
        case 4: l.start+=256; break;
        case 5: l.limit+=256; break;
        case 6: l.load.halted=false; break;
        case 7: l.load.mailbox=1; break;
        case 8: l.queues.command.index=1; break;
        case 9: l.queues.message.end+=4; l.memory.bytes=msg+40; break;
        case 10: l.queues.command.end=l.queues.message.base+4; break;
        case 11: l.queues.message.base+=4; break;
        case 12: l.queues.command.base+=1; break;
        case 13: l.memory.base=base^emem; break;
        case 14: l.memory.bytes=65540; break;
        }
        QueueTransport t(b);
        assert(!t.begin(l) && !b.operations && !b.checks);
        stopped(b,t);
    }
    for (unsigned i=0; i<8; ++i) {
        Board b(base,36,40);
        QueueTransport t(b);
        assert(t.begin(b.lease));
        switch (i) {
        case 0: b.now.us-=2; break;
        case 1: ++b.now.generation; break;
        case 2: b.now.us=b.lease.authenticatedAt.us+Exchange::queueUs; break;
        case 3: store(b.ram+msg+8,base+cmd+8); break;
        case 4: b.ram[msg+12]=44; break;
        case 5: b.ram[msg+23]=0; break;
        case 6: b.message.head+=4; break;
        case 7: b.command.tail-=4; break;
        }
        assert(!t.step() && !b.acks && !b.commands);
        stopped(b,t);
    }
    for (unsigned i=0; i<8; ++i) {
        Board b(base,36,40);
        QueueTransport t(b);
        assert(t.begin(b.lease) && t.step() && t.step());
        b.command.tail=b.command.head;
        b.respond();
        switch (i) {
        case 0: ++b.ram[msg+3]; break;
        case 1: b.ram[msg+1]=32; break;
        case 2: b.ram[msg+12]=3; break;
        case 3: b.ram[msg+8]=1; break;
        case 4: b.now.us+=Exchange::replyUs; break;
        case 5: b.message.head+=4; break;
        case 6: b.message.tail-=4; break;
        case 7: b.command.head-=4; break;
        }
        assert(!t.step() && b.commands==1 && b.acks==1);
        stopped(b,t);
    }
    Board alias(base,36,40);
    QueueTransport q(alias);
    alias.overwrite=true;
    assert(q.begin(alias.lease) && q.step() && !q.step() && !alias.commands);
    stopped(alias,q);

    Board stalled(base,0,40);
    QueueTransport t(stalled);
    stalled.frozen=true;
    stalled.message.head=stalled.message.tail;
    assert(t.begin(stalled.lease));
    for (unsigned i=0; i<QueueTransport::maxSteps; ++i) assert(t.step());
    assert(!t.step() && !stalled.acks && !stalled.commands);
    stopped(stalled,t);
}

static void stale(uint32_t base) {
    for (unsigned i=0; i<3; ++i) {
        Board b(base,36,40);
        QueueTransport t(b);
        assert(t.begin(b.lease) && t.step() && t.step());
        const uint32_t old=b.command.tail;
        if (i==0) b.respond();
        else b.command.tail=i==1 ? b.command.head : b.lease.queues.command.base;
        assert(t.step() && t.state()==State::waiting);
        if (i==0) b.message.head=b.message.tail;
        else b.command.tail=old;
        assert(!t.step() && b.acks==1);
        stopped(b,t);
    }
#ifdef ORCHARD_SEC2_FECS
    for (unsigned i=0; i<6; ++i) {
        Board b(base,36,40);
        b.immediate=true;
        QueueTransport t(b);
        assert(t.begin(b.lease));
        for (unsigned j=0; j<5; ++j) assert(t.step());
        assert(t.state()==State::complete);
        switch (i) {
        case 0: b.now.us+=Exchange::replyUs; break;
        case 1: ++b.now.generation; break;
        case 2: b.message.head=b.message.tail=base+msg; break;
        case 3: b.command.head=b.command.tail=base+cmd; break;
        case 4: t.cancel(); break;
        case 5: break;
        }
        orchard::pascal::gr::fecs::Session s;
        assert(!s.start(t,i==5) && s.state()==decltype(s)::State::failed);
        stopped(b,t);
    }
#endif
}

#ifdef ORCHARD_ACR_SPACE
#include "gp106_acr.inc"
#endif

int main() {
    const auto stops=closeInside(0)+closeInside(emem);
    std::printf("SEC2: stopped at %u synchronous cancellation or reentry points.\n",stops);
#ifdef ORCHARD_ACR_SPACE
    acrTests();
#endif
    unsigned count=0, failures=0, blocks=0;
    for (uint32_t base : {0u,emem}) {
        for (unsigned size=40; size<=256; size+=4) {
            for (unsigned offset=0; offset<size; offset+=4) {
                for (bool reverse : {true,false}) {
                    Board b(base,offset,size,reverse);
                    b.immediate=true;
                    b.lease.authenticatedAt.generation=b.now.generation=1+count%16;
                    QueueTransport t(b);
                    assert(run(b,t));
                    ++count;
                    blocks+=b.blocks;
                }
            }
        }
        for (unsigned offset : {0u,16u,36u}) failures+=faults(base,offset);
        delayed(base,true);
        delayed(base,false);
        invalid(base);
        stale(base);
    }
    std::printf("SEC2 transport: %u ring cases, %u PIO blocks, %u injected failures. Host only.\n",
                count,blocks,failures);
}
