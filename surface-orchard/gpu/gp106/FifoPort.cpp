// SPDX-License-Identifier: MIT
#include "FifoPort.hpp"

namespace orchard::pascal::channel {
namespace {
constexpr uint32_t global=0x2000, slotBase=0x800000, busy=0x100000;
constexpr uint32_t list=0x2270, pending=0x2284, preempt=0x2634;
static_assert(page==4096 && pending+15*8<global+page && preempt<global+page);

bool exact(FifoPage p,uint64_t offset) {
    auto start=reinterpret_cast<uintptr_t>(p.words);
    return start && !(start%page) && start<=~uintptr_t(0)-page &&
           p.length==page && p.barOffset==offset;
}

bool separate(const uint8_t *snapshot,FifoPage io) {
    const auto address=reinterpret_cast<uintptr_t>(snapshot);
    const auto base=reinterpret_cast<uintptr_t>(io.words);
    return address && address<=~uintptr_t(0)-page && (address+page<=base || address>=base+page);
}

bool same(const ChannelReading &a,const ChannelReading &b) {
    return a.generation==b.generation && a.ticket==b.ticket && a.ordinal==b.ordinal &&
        a.nowUs==b.nowUs && a.channel==b.channel && a.group==b.group && a.route==b.route &&
        a.instance==b.instance && a.schedule==b.schedule && a.preemption==b.preemption &&
        a.exclusive==b.exclusive && a.drained==b.drained && a.faultFree==b.faultFree &&
        a.enginesIdle==b.enginesIdle;
}
}

bool FifoPort::current() {
    if (failed_ || !owner_.current(id_,views_)) return fail();
    const auto now=owner_.nowUs();
    if (now<time_) return fail();
    time_=now;
    return true;
}

bool FifoPort::timely(SubmissionWindow window) {
    return current() && window.open(time_);
}

bool FifoPort::inspect(const Binding &id,ScheduleReadback &out) {
    if (failed_ || next_!=Action::refused || !id.generation || id.channel>=4096 ||
        id.group>=4096 || id.runQueue>1 || !id.instance || id.instance%page ||
        id.instance>=vaLimit) return fail();
    id_=id;
    time_=owner_.nowUs();
    ScheduleReadback data{};
    if (!owner_.inspect(id_,views_,data)) return fail();
    const auto &a=data.before, &b=data.after;
    const uint64_t slotPage=slotBase+(id.channel*8/page)*page;
    if (!exact(views_.global,global) || !exact(views_.slot,slotPage) ||
        views_.global.words==views_.slot.words || views_.generation!=id.generation ||
        !views_.ticket || views_.ticket!=a.ticket || a.ticket!=b.ticket ||
        a.generation!=id.generation || a.generation!=b.generation ||
        !a.idle || !b.idle || !a.exclusive || !b.exclusive || !a.ordinal ||
        !b.ordinal || b.ordinal!=a.ordinal+1 || a.id>=16 || a.id!=b.id ||
        a.queues!=b.queues || (a.queues&~3u) || !(a.queues&(1u<<id.runQueue)) ||
        !a.offset || a.offset!=b.offset || a.offset%page || a.offset>=vaLimit ||
        !separate(data.page,views_.global) || !separate(data.page,views_.slot) ||
        data.bytes!=page || !current()) return fail();
    route_=a.id;
    listPage_=uint32_t(a.offset>>12);
    last_.ordinal=b.ordinal;
    next_=Action::bind;
    out=data;
    return true;
}

bool FifoPort::sample(const Binding &id,ChannelReading &out) {
    bool idle=false;
    if (failed_ || outstanding_ || next_==Action::refused || !(id_==id) ||
        last_.ordinal==~uint64_t(0) || !current() ||
        !owner_.drain(id_,views_,idle) || !current()) return fail();
    const uint32_t instance=views_.slot.words[(id_.channel*8%page)/4];
    const uint32_t expected=(next_==Action::bind || next_==Action::released)
        ? 0 : 0x80000000u|uint32_t(id_.instance>>12);
    if (instance!=expected || !current()) return fail();
    const uint32_t schedule=views_.global.words[(pending+route_*8-global)/4];
    if (schedule==UINT32_MAX || !current()) return fail();
    const uint32_t preemption=views_.global.words[(preempt-global)/4];
    if (preemption==UINT32_MAX || !current() ||
        ((schedule&busy) && next_!=Action::online && next_!=Action::unbind) ||
        ((preemption&busy) && next_!=Action::remove)) return fail();
    last_={id_.generation,views_.ticket,last_.ordinal+1,time_,id_.channel,id_.group,
           route_,instance,schedule,preemption,true,true,true,idle};
    // Both terminal observations are consumed by ScheduledEngine without
    // a perform call. A pending completion still requires a bounded wait.
    if (next_==Action::online && !(schedule&busy)) next_=Action::stop;
    else if (next_==Action::released) failed_=true;
    else outstanding_=true;
    out=last_;
    return true;
}

bool FifoPort::perform(const Binding &id,const ChannelReading &r,ChannelCommand c,SubmissionWindow window) {
    if (failed_ || !outstanding_ || !(id_==id) || !same(r,last_) ||
        window.duration!=Runlist::budgetUs || !window.open(r.nowUs)) return fail();
    outstanding_=false;
    const bool waiting=(r.schedule|r.preemption)&busy;
    if (waiting) {
        if (c.action!=Action::wait || c.offset || c.mask || c.data || c.tail ||
            !timely(window) || !owner_.pause(window) || !timely(window)) return fail();
        return true;
    }
    if (c.action!=next_) return fail();
    // Reconstruct all destinations from the lease. Never index a mapped
    // page with a command offset. No retry, including after the first word
    // of a commit or an ambiguous final time/ownership check.
    const uint32_t slot=slotBase+id_.channel*8;
    auto *instance=views_.slot.words+(slot%page)/4;
    auto *regs=views_.global.words;
    switch (c.action) {
    case Action::bind:
    case Action::unbind: {
        const bool bind=c.action==Action::bind;
        const uint32_t value=bind ? 0x80000000u|uint32_t(id_.instance>>12) : 0;
        if (!r.enginesIdle || c.offset!=slot || c.mask || c.data!=value || c.tail ||
            !timely(window)) return fail();
        *instance=value;
        next_=bind ? Action::start : Action::released;
        break;
    }
    case Action::start:
    case Action::stop: {
        const bool start=c.action==Action::start;
        const uint32_t bit=start ? 0x400u : 0x800u;
        if ((start && !r.enginesIdle) || c.offset!=slot+4 || c.mask!=bit || c.data!=bit ||
            c.tail || !timely(window)) return fail();
        const uint32_t before=instance[1];
        if (before==UINT32_MAX || !timely(window)) return fail();
        instance[1]=before|bit;
        next_=start ? Action::insert : Action::preempt;
        break;
    }
    case Action::insert:
    case Action::remove: {
        const bool insert=c.action==Action::insert;
        const uint32_t count=(route_<<20)|(insert ? 2u : 0u);
        if ((insert && !r.enginesIdle) || c.offset!=list || c.mask || c.data!=listPage_ ||
            c.tail!=count || !timely(window)) return fail();
        regs[(list-global)/4]=listPage_;
        if (!timely(window)) return fail();
        regs[(list+4-global)/4]=count;
        next_=insert ? Action::online : Action::unbind;
        break;
    }
    case Action::preempt:
        if (c.offset!=preempt || c.data!=(0x01000000u|id_.group) || c.mask ||
            c.tail || !timely(window)) return fail();
        regs[(preempt-global)/4]=0x01000000u|id_.group;
        next_=Action::remove;
        break;
    default: return fail();
    }
    if (!timely(window)) return fail();
    return true;
}
}
