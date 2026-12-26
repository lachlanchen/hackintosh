// SPDX-License-Identifier: MIT
// Exercise actual GP106 queue operations on two private RAM pages. A command
// strobe is not the device's enable readback on the next drained sample.
#ifdef KERNEL
#error "Host test only"
#endif
#include "../gpu/gp106/FifoPort.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>

using namespace orchard::pascal;
using namespace orchard::pascal::channel;

namespace {
struct Board final : FifoOwner {
    alignas(page) mutable uint32_t global[page/4]{};
    alignas(page) uint32_t slots[page/4]{};
    bool interruptCommit=false;
    uint8_t image[page]{};
    uint64_t nowUs() const override { return 10; }
    bool inspect(const Binding &id,FifoViews &v,ScheduleReadback &r) override {
        v={{global,0x2000,page},{slots,fifo::slotPage(id.channel),page},1,2};
        r={{1,2,1,0x3000,6,1,true,true},{1,2,2,0x3000,6,1,true,true},image,page};
        return true;
    }
    bool current(const Binding &,const FifoViews &) const override {
        if (interruptCommit && global[0x270/4]) global[0x634/4]=0xdead0000;
        return true;
    }
    bool drain(const Binding &,const FifoViews &,bool &idle) override { idle=true; return true; }
    bool pause(SubmissionWindow) override { return false; }
};

enum class Fault { none, schedule, preempt, control, wrongState, late, changed, strobe,
                   lateSchedule, latePreempt, partial };

bool exercise(Target target,unsigned channel,Fault fault,unsigned turn,uint32_t bad) {
    Board b;
    FifoPort fifoPort(b);
    SchedulerPort &port=fifoPort;
    const Binding id{1,0,0,0x1000,0x2000,channel,7,0,123,target};
    const auto slot=fifo::slot(channel),list=pageWord(target,0x3000);
    auto &control=b.slots[slot%page/4+1];
    constexpr SubmissionWindow window{0,Runlist::budgetUs};
    const ChannelCommand steps[]={
        {Action::bind,slot,0,id.bindWord()}, {Action::start,slot+4,0x400,0x400},
        {Action::insert,0x2270,0,list,0x600002}, {Action::online},
        {Action::stop,slot+4,0x800,0x800}, {Action::preempt,0x2634,0,0x1000007},
        {Action::remove,0x2270,0,list,0x600000}, {Action::unbind,slot}, {Action::released}
    };
    ScheduleReadback view{};
    assert(port.inspect(id,view));
    ChannelReading r{};
    uint32_t prior[2][page/4]{};
    for (unsigned n=0;n<9;++n) {
        // Hardware consumes write-one commands before the next drain.
        if (n==2) { assert(control==0x400); control=1; }
        if (n==5) { assert(control==0x801); control=0; }
        const bool inject=fault!=Fault::none && n==turn;
        if (inject) {
            if (fault==Fault::schedule) b.global[(fifo::status(6)-fifo::global)/4]=bad;
            if (fault==Fault::preempt) b.global[(fifo::preempt-fifo::global)/4]=bad;
            if (fault==Fault::control) control=bad;
            if (fault==Fault::wrongState) control^=1;
        }
        std::memcpy(prior[0],b.global,page);
        std::memcpy(prior[1],b.slots,page);
        bool accepted=port.sample(id,r);
        if (std::memcmp(prior[0],b.global,page) || std::memcmp(prior[1],b.slots,page)) return false;
        if (inject) {
            if (fault==Fault::late) control=bad;
            if (fault==Fault::lateSchedule) b.global[(fifo::status(6)-fifo::global)/4]=bad;
            if (fault==Fault::latePreempt) b.global[0x634/4]=bad;
            if (fault==Fault::changed) b.slots[slot%page/4]^=1;
            if (fault==Fault::strobe) control|=bad;
            std::memcpy(prior[0],b.global,page);
            std::memcpy(prior[1],b.slots,page);
            if (fault==Fault::partial) {
                b.interruptCommit=true;
                prior[0][0x270/4]=list;
                prior[0][0x634/4]=0xdead0000;
            }
        }
        if (accepted && n!=3 && n!=8) accepted=port.perform(id,r,steps[n],window);
        if (!inject) {
            if (!accepted) return false;
            continue;
        }
        return !accepted && !port.sample(id,r) && !port.perform(id,r,steps[n],window) &&
               !std::memcmp(prior[0],b.global,page) && !std::memcmp(prior[1],b.slots,page);
    }
    return fault==Fault::none;
}
}

int main() {
    unsigned total=0,failed=0;
    for (auto target:{Target::video,Target::coherent}) for (auto channel:{0u,511u,512u,4095u}) {
        assert(exercise(target,channel,Fault::none,0,0));
        ++total;
        if (!exercise(target,channel,Fault::partial,2,0)) ++failed;
        for (unsigned n=0;n<9;++n) {
            ++total;
            if (!exercise(target,channel,Fault::wrongState,n,0)) ++failed;
            if (n!=3 && n!=8) {
                ++total;
                if (!exercise(target,channel,Fault::changed,n,0)) ++failed;
                for (auto fault:{Fault::lateSchedule,Fault::latePreempt})
                    for (auto word:{0xbad00000u,0xdead0000u,UINT32_MAX,0x100000u}) {
                        ++total;
                        if (!exercise(target,channel,fault,n,word)) ++failed;
                    }
                for (auto bits:{0x100u,0x400u,0x800u,0xc00u}) {
                    ++total;
                    if (!exercise(target,channel,Fault::strobe,n,bits)) ++failed;
                }
            }
            for (auto word:{0xbad00000u,0xbadfffffu,0xdead0000u,0xdeadffffu,UINT32_MAX}) {
                for (auto fault:{Fault::schedule,Fault::preempt,Fault::control,Fault::late}) {
                    if (fault==Fault::late && (n==3 || n==8)) continue;
                    ++total;
                    if (!exercise(target,channel,fault,n,word)) ++failed;
                }
            }
        }
    }
    std::printf("GP106 FIFO readback: %u of %u interruptions not contained. No GPU access.\n",failed,total);
    return failed!=0;
}
