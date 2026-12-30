// SPDX-License-Identifier: MIT
#include "FifoPort.hpp"

namespace orchard::pascal::channel {
namespace {
constexpr uint32_t global=fifo::global, busy=fifo::pending;
constexpr uint32_t list=0x2270, preempt=fifo::preempt;
static_assert(page==4096 && fifo::status(fifo::lists-1)<global+page && preempt<global+page);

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

#ifdef ORCHARD_UPLOAD_PORT
bool FifoPort::pin(const TrainingPins &p) {
    if (failed_ || pins_.generation || id_.generation || !p.sane()) return fail();
    pins_=p;
    return true;
}

// Check every word, including the zero tail, against the uploaded image.
// A matching owner snapshot alone does not prove what the GPU can fetch.
bool FifoPort::compareList(SubmissionWindow window,const uint8_t *snapshot) {
    const volatile uint32_t *words=pins_.at(pins_.list);
    for (unsigned i=0;i<page/4;++i) {
        if (!(i%64) && !timely(window)) return fail();
        const uint32_t expected=i<4 ? pins_.entry[i] : 0;
        if (snapshot) {
            uint32_t value;
            __builtin_memcpy(&value,snapshot+4*i,sizeof(value));
            if (value!=expected) return fail();
        }
        if (words[i]!=expected) return fail();
    }
    return timely(window) || fail();
}
#endif

bool FifoPort::current() {
    if (failed_ || !owner_.current(id_,views_)) return fail();
#ifdef ORCHARD_UPLOAD_PORT
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    const auto selected=pins_.selector.words[pramin::selector%page/4];
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    if (selected!=pramin::window(pins_.userd) || !owner_.current(id_,views_)) return fail();
#endif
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
        id.bindWord()==UINT32_MAX) return fail();
#ifdef ORCHARD_UPLOAD_PORT
    if (!pins_.generation || id.generation!=pins_.generation || id.userd!=pins_.userd ||
        id.channel!=pins_.channel || id.target!=Target::video) return fail();
#endif
    id_=id;
    time_=owner_.nowUs();
#ifdef ORCHARD_UPLOAD_PORT
    const SubmissionWindow deadline{time_,Runlist::budgetUs};
#endif
    ScheduleReadback data{};
    if (!owner_.inspect(id_,views_,data)) return fail();
    const auto &a=data.before, &b=data.after;
    const uint64_t slotPage=fifo::slotPage(id.channel);
    if (!views_.global.exact(global) || !views_.slot.exact(slotPage) ||
        views_.global.words==views_.slot.words || views_.generation!=id.generation ||
        !views_.ticket || views_.ticket!=a.ticket || a.ticket!=b.ticket ||
        a.generation!=id.generation || a.generation!=b.generation ||
        !a.idle || !b.idle || !a.exclusive || !b.exclusive || !a.ordinal ||
        !b.ordinal || b.ordinal!=a.ordinal+1 || a.id>=fifo::lists || a.id!=b.id ||
        a.queues!=b.queues || (a.queues&~3u) || !(a.queues&(1u<<id.runQueue)) ||
        !a.offset || a.offset!=b.offset || a.offset%page || a.offset>=vaLimit ||
        !separate(data.page,views_.global) || !separate(data.page,views_.slot) ||
        data.bytes!=page) return fail();
#ifdef ORCHARD_UPLOAD_PORT
    const auto snapshot=reinterpret_cast<uintptr_t>(data.page);
    const auto base=reinterpret_cast<uintptr_t>(pins_.aperture);
    if (views_.global.words!=pins_.global.words || views_.slot.words!=pins_.slot.words ||
        views_.ticket!=pins_.ticket || a.offset!=pins_.list || a.id!=pins_.route ||
        !separate(data.page,pins_.selector) ||
        (snapshot<base+pramin::span && base<snapshot+page) ||
        !compareList(deadline,data.page)) return fail();
#endif
    if (!current()) return fail();
    route_=a.id;
    listPage_=pageWord(id.target,a.offset);
    last_.ordinal=b.ordinal;
    next_=Action::bind;
    out=data;
    return true;
}

bool FifoPort::channelState(uint32_t &instance,uint32_t &control) {
    const auto *slot=views_.slot.words+(fifo::slot(id_.channel)%page)/4;
    const auto expected=(next_==Action::bind || next_==Action::released) ? 0u : id_.bindWord();
    const bool enabled=next_==Action::insert || next_==Action::online || next_==Action::stop;
    instance=slot[0];
    if (instance!=expected || !current()) return fail();
    control=slot[1];
    return (fifo::channelState(control,enabled) && current()) || fail();
}

bool FifoPort::sample(const Binding &id,ChannelReading &out) {
    bool idle=false;
    if (failed_ || outstanding_ || next_==Action::refused || !(id_==id) ||
        last_.ordinal==~uint64_t(0) || !current() ||
        !owner_.drain(id_,views_,idle) || !current()) return fail();
    // A successful command write is not proof the device acted on it.
    uint32_t instance,control;
    if (!channelState(instance,control) || route_>=fifo::lists) return fail();
    const uint32_t schedule=views_.global.words[(fifo::status(route_)-global)/4];
    if (!fifo::readable(schedule) || !current()) return fail();
    const uint32_t preemption=views_.global.words[(preempt-global)/4];
    if (!fifo::readable(preemption) || !current() ||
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
    const uint32_t slot=fifo::slot(id_.channel);
    auto *instance=views_.slot.words+(slot%page)/4;
    auto *regs=views_.global.words;
    // A queue can change after the drain, including between the two
    // register writes of a commit. Never complete a stale submission.
    uint32_t control;
    auto unchanged=[&]() {
        uint32_t observed;
#ifdef ORCHARD_DEVICE_WINDOW
        // An engine can become active after sample(), including after
        // just the base half of a runlist commit. Never send the count
        // on the strength of an older idle observation.
        if (c.action==Action::bind || c.action==Action::start ||
            c.action==Action::insert || c.action==Action::unbind) {
            bool idle=false;
            if (!timely(window) || !owner_.drain(id_,views_,idle) || !idle) return false;
        }
#endif
        return timely(window) && regs[(fifo::status(route_)-global)/4]==r.schedule &&
            timely(window) && regs[(preempt-global)/4]==r.preemption && timely(window) &&
            channelState(observed,control) && observed==r.instance && window.open(time_);
    };
    if (!unchanged()) return fail();
#ifdef ORCHARD_UPLOAD_PORT
    if ((c.action==Action::bind || c.action==Action::insert) &&
        (!compareList(window,nullptr) || !unchanged())) return fail();
#endif
    switch (c.action) {
    case Action::bind:
    case Action::unbind: {
        const bool bind=c.action==Action::bind;
        const uint32_t value=bind ? id_.bindWord() : 0;
        if (!r.enginesIdle || c.offset!=slot || c.mask || c.data!=value || c.tail ||
            !timely(window)) return fail();
        *instance=value;
        next_=bind ? Action::start : Action::released;
        break;
    }
    case Action::start:
    case Action::stop: {
        const bool start=c.action==Action::start;
        const uint32_t bit=start ? fifo::enable : fifo::disable;
        if ((start && !r.enginesIdle) || c.offset!=slot+4 || c.mask!=bit || c.data!=bit ||
            c.tail) return fail();
        instance[1]=control|bit;
        next_=start ? Action::insert : Action::preempt;
        break;
    }
    case Action::insert:
    case Action::remove: {
        const bool insert=c.action==Action::insert;
        const uint32_t count=(route_<<20)|(insert ? 2u : 0u);
        if ((insert && !r.enginesIdle) || c.offset!=list || c.mask || c.data!=listPage_ ||
            c.tail!=count || !timely(window)) return fail();
        // nvgpu skips the base write when retiring the last entry.
        if (insert || id_.target==Target::video) {
            regs[(list-global)/4]=listPage_;
            if (!unchanged()) return fail();
        }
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
