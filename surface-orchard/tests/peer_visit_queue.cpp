// SPDX-License-Identifier: GPL-2.0-only
#include "PeerVisitQueue.hpp"
#include <cassert>
#include <cstdio>
#include <initializer_list>

using namespace orchard::wifi;
using Queue=PeerVisitQueue;
extern "C" {
void visit_start(void *,unsigned,unsigned);
void visit_step(unsigned,unsigned);
void visit_check(unsigned,unsigned);
void visit_answer(unsigned,unsigned,unsigned,unsigned,unsigned);
void visit_end(unsigned);
}

struct Run {
    Queue queue;
    ChannelPlan plan{};
    uint8_t channel;
    unsigned ms;
    enum Task { Start, Advance, Stop, Peer, Home } next=Start;

    Run(uint8_t ch,unsigned duration,bool shared,bool enabled=true) : channel(ch), ms(duration) {
        plan.country[0]='U'; plan.country[1]='S';
        plan.channels[6]=plan.channels[36]=plan.channels[ch]=1;
        visit_start(this,shared,enabled);
    }

    void step(Task task,unsigned fault=0,unsigned us=20) {
        next=task;
        visit_step(us,fault);
        assert(next==Advance);
    }

    void answer(bool remove,unsigned fault=0,unsigned us=20) const {
        assert(queue.pending());
        visit_answer(remove,channel,ms,us,fault);
    }

    int turn(void *a,uint64_t at) {
        const auto task=next;
        next=Advance;
        if (task==Start) {
            const PeerWindow::Budget b{at,at+200+1000*ms,100,100,36,channel,true,true,true};
            return queue.begin(a,plan,b,at);
        }
        if (task==Home || task==Peer)
            queue.receipt(task==Home ? 36 : channel,{at-3,at-1,at});
        return queue.poll(a,at,task==Stop);
    }
};

extern "C" int visit_turn(void *v,void *a,t_u64 us) {
    return static_cast<Run *>(v)->turn(a,us);
}

extern "C" void visit_queues() {
    unsigned returned=0;
    for (uint8_t ch:{6,44,149}) for (unsigned ms=1;ms<=16;++ms)
        for (unsigned flags=0;flags<4;++flags) {
            Run r(ch,ms,flags&1);
            r.step(Run::Start);
            assert(r.queue.phase()==Queue::Setting);
            visit_check(1,0);
            if (flags&2) r.step(Run::Peer);
            r.answer(false);
            visit_check(0,1);
            if (!(flags&2)) {
                assert(r.queue.phase()==Queue::Waiting);
                r.step(Run::Peer);
            }
            assert(r.queue.phase()==Queue::Listening);
            r.step(Run::Stop);
            assert(r.queue.phase()==Queue::Removing);
            r.answer(true);
            assert(r.queue.phase()==Queue::CheckingHome);
            r.step(Run::Home);
            assert(r.queue.phase()==Queue::Returned && !r.queue.pending());
            r.step(Run::Start);
            assert(r.queue.phase()==Queue::Returned);
            visit_end(0);
            ++returned;
        }
    std::printf("Paired dwell: %u full worker round trips in both receipt orders. No hardware.\n",returned);
    unsigned rejected=0,damaged=0;
    for (unsigned shared=0;shared<2;++shared) {
        for (unsigned fault=0;fault<=11;++fault) {
            Run r(44,7,shared,fault!=0);
            r.step(Run::Start,fault<=10 ? fault : 0,fault==11 ? 250000 : 2);
            assert(r.queue.phase()==Queue::Failed && !r.queue.pending());
            visit_end(0);
            ++rejected;
        }
        for (unsigned removal=0;removal<2;++removal)
            for (unsigned fault=1;fault<=(removal ? 11u : 14u);++fault) {
                Run r(149,8,shared);
                r.step(Run::Start);
                if (removal) {
                    r.answer(false);
                    r.step(Run::Stop);
                }
                r.answer(removal,fault);
                assert(r.queue.phase()==Queue::Failed && !r.queue.pending());
                r.step(Run::Home);
                assert(r.queue.phase()==Queue::Failed);
                visit_end(removal);
                ++damaged;
            }
    }
    std::printf("Visit isolation: %u preflight stops, %u refused responses.\n",rejected,damaged);
    for (unsigned shared=0;shared<2;++shared) {
        // Cancellation and silent arrival both still require a REMOVE,
        // its completion and a later time-bounded home observation.
        for (unsigned scenario=0;scenario<7;++scenario) {
            Run r(44,7,shared);
            r.step(Run::Start);
            if (scenario==0 || scenario==1) {
                r.step(Run::Stop,0,scenario ? 201 : 10);
                assert(r.queue.pending());
                visit_check(1,0);
            }
            r.answer(false);
            if (scenario==1) {
                assert(!r.queue.pending() && r.queue.phase()==Queue::Failed);
                visit_end(1);
                continue;
            }
            if (scenario==2) r.step(Run::Advance,0,90);
            if (scenario==3) {
                r.step(Run::Peer);
                r.step(Run::Advance,0,6960);
            }
            if (scenario>=4) r.step(Run::Stop,scenario==4 ? 10 : 0);
            assert(r.queue.pending() && r.queue.phase()==Queue::Removing);
            r.answer(true,0,scenario==5 ? 101 : 20);
            if (scenario==5) assert(r.queue.phase()==Queue::Failed);
            else {
                assert(r.queue.phase()==Queue::CheckingHome);
                r.step(Run::Home,scenario==6 ? 2 : 0);
                if (scenario==4 || scenario==6) {
                    assert(r.queue.phase()==Queue::CheckingHome);
                    r.step(Run::Advance,0,100);
                    assert(r.queue.phase()==Queue::Failed);
                } else assert(r.queue.phase()==Queue::Returned);
            }
            visit_end(0);
        }
    }
    std::puts("Visit cleanup: 14 cancellation, silence, expiry, late completion and association changes.");
    for (unsigned busy=11;busy<=16;++busy) for (unsigned phase=0;phase<3;++phase) {
        Run r(6,6,true);
        r.step(Run::Start,phase ? 0 : busy);
        if (!phase) {
            assert(r.queue.phase()==Queue::Failed);
        } else {
            if (phase==1) r.step(Run::Advance,busy);
            r.answer(false);
            if (phase==2) r.step(Run::Advance,busy);
            assert(r.queue.phase()==Queue::Removing);
            r.answer(true);
            r.step(Run::Home);
            assert(r.queue.phase()==Queue::Returned);
        }
        visit_end(0);
    }
    std::puts("Station priority: 18 busy states before, during and after SET.");
}
