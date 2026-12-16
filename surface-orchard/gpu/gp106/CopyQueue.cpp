// SPDX-License-Identifier: MIT
#include "CopyQueue.hpp"

namespace orchard::pascal::copy {
using channel::Action;
using channel::Runlist;

bool Queue::timely(SubmissionWindow w) {
    const auto now=owner_.nowUs();
    if (now<last_ || !w.open(now) || !memory_.current(hold_)) return false;
    last_=now;
    return true;
}

bool Queue::active(SubmissionWindow w) {
    return timely(w) && owner_.current(id_,block_) && timely(w);
}

bool Queue::check(const InstanceReadback &i,const channel::ScheduleReadback &s) const {
    const auto &p=memory_.placement_;
    const auto &a=s.before,&b=s.after;
    if (i.generation!=p.generation || i.ticket!=p.ticket || i.offset!=id_.instance ||
        i.length!=page || !memory_.separate(i.bytes,page) || s.bytes!=page ||
        !memory_.separate(s.page,page) ||
        (id_.target==channel::Target::coherent ? block_.words!=memory_.hostUserd()
                                             : !memory_.separate(block_.words,block_.length)) ||
        a.generation!=p.generation || b.generation!=p.generation ||
        a.ticket!=p.ticket || b.ticket!=p.ticket ||
        a.offset!=p.runlist || b.offset!=p.runlist ||
        p.lane.list>=channel::fifo::lists ||
        a.id!=p.lane.list || b.id!=p.lane.list || a.queues!=1 || b.queues!=1 ||
        !a.idle || !b.idle || !a.exclusive || !b.exclusive ||
        a.ordinal<=p.ordinal || !b.ordinal || b.ordinal!=a.ordinal+1 ||
        b.ordinal>UINT64_MAX-2*(Runlist::maxWaits+5)) return false;
    const auto v=reinterpret_cast<uintptr_t>(i.bytes),l=reinterpret_cast<uintptr_t>(s.page);
    const auto u=reinterpret_cast<uintptr_t>(block_.words);
    if ((v<l+page && l<v+page) || (u<v+page && v<u+block_.length) ||
        (u<l+page && l<u+block_.length)) return false;
    const auto &image=*memory_.image_;
    if (__builtin_memcmp(i.bytes,image.instance,page) ||
        __builtin_memcmp(s.page,image.runlist,sizeof(image.runlist))) return false;
    for (unsigned n=sizeof(image.runlist);n<page;++n) if (s.page[n]) return false;
    // Before bind the entire selected USERD must be zero, not just GET and PUT.
    for (unsigned n=0;n<channel::userdBytes/4;++n) if (block_.words[n]) return false;
    return true;
}

bool Queue::start(SubmissionWindow w) {
    const auto &p=memory_.placement_;
    const auto &image=*memory_.image_;
    InstanceReadback i{};
    channel::ScheduleReadback list{};
    if (!timely(w) || !owner_.stage(id_,p,{image.instance,image.userd,image.runlist},w,i) ||
        !timely(w) || !owner_.acquire(id_,block_) || !block_.valid(id_) ||
        block_.ticket!=p.ticket || !active(w) || !fifo_.inspect(id_,list) || !active(w) ||
        !check(i,list) || !active(w) ||
        memory_.verify(hold_,State::initial)!=kIOReturnSuccess || !active(w)) return false;
    const auto base=channel::pageWord(id_.target,p.runlist);
    if (base==UINT32_MAX) return false;
    arm({base,(p.lane.list<<20)|2u},list.after.ordinal);
    return drive(false,w);
}

bool Queue::drive(bool retiring,SubmissionWindow w) {
    for (unsigned n=0;n<Runlist::maxWaits+5;++n) {
        channel::ChannelReading r{};
        if (!active(w) || !fifo_.sample(id_,r) || r.nowUs<last_ || !active(w) ||
            r.nowUs>last_) return false;
        const auto c=transition(id_,memory_.placement_.ticket,r,retiring);
        if (c.action==Action::refused) return false;
        if (c.action==Action::online || c.action==Action::released)
            return c.action==(retiring ? Action::released : Action::online);
        if (!active(w) || !fifo_.perform(id_,r,c,w) || !active(w)) return false;
    }
    return false;
}

bool Queue::transfer(SubmissionWindow w) {
    auto &get=block_.words[channel::gpGet/4],&put=block_.words[channel::gpPut/4];
    if (!active(w) || !owner_.beforePut(id_,block_,w) || !active(w) || get || put || !active(w))
        return false;
    // Exactly two private descriptors. There is no API to advance PUT again.
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    put=2;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    if (!active(w) || put!=2 || !active(w) ||
        !owner_.awaitIdle(id_,memory_.placement_.lane,w) || !active(w) ||
        !owner_.drainDeviceWrites(id_,block_) || !active(w)) return false;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    return get==2 && put==2 && active(w);
}

Outcome Queue::isolate() {
    phase_=Phase::failed;
    isolated_=true;
    owner_.isolate(id_);
    return Outcome::isolated;
}

Outcome Queue::run() {
    if (used_) return Outcome::refused;
    used_=true;
    if (memory_.verifyInitial(hold_)!=kIOReturnSuccess) return Outcome::refused;
    id_=memory_.binding();
    memory_.attempted_=true;
    memory_.pinned_=true;
    if (!start({owner_.nowUs(),Runlist::budgetUs}) ||
        !transfer({owner_.nowUs(),Runlist::budgetUs}) ||
        !drive(true,{owner_.nowUs(),Runlist::budgetUs}) || !owner_.revoke(id_)) return isolate();
    block_={};
    memory_.pinned_=false;
    return memory_.verify(hold_,State::completed)==kIOReturnSuccess ?
        Outcome::copied : Outcome::mismatch;
}

bool Queue::releaseAfterReset() {
    if (!isolated_ || !memory_.pinned_ || !owner_.resetConfirmed(id_)) return false;
    isolated_=false;
    block_={};
    memory_.pinned_=false;
    return true;
}
}
