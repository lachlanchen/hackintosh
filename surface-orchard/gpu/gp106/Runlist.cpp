// SPDX-License-Identifier: MIT
#include "Runlist.hpp"

namespace orchard::pascal::channel {
static_assert(page==4096 && sizeof(Image::runlist)==16);

Runlist::Runlist(QueueBacking &q,const frame::Arena &arena,frame::Grant grant)
    :queue_(q),arena_(arena),grant_(grant),serial_(q.serial_) {}

bool Runlist::encode(const gr::Input &in,const Image &base,const gr::Overlay &overlay,
                     const uint8_t *workspace,size_t bytes,RunlistReading a,RunlistReading b,
                     const uint8_t *snapshot,size_t length,RunlistCommand &out) {
    if (consumed_) return false;
    consumed_=true;
    if (!serial_ || queue_.serial_!=serial_ || !queue_.claimed() ||
        queue_.pinned() || queue_.runlistAttempted_) return false;
    // A new wrapper around the same claim must not recover a refused bind.
    queue_.runlistAttempted_=true;
    gr::Reservation pageInVram{};
    const auto &id=queue_.identity_;
    if (!snapshot || length!=page || queue_.verified() || !queue_.backing() ||
        !arena_.runlist(grant_,in,pageInVram) || pageInVram.bytes!=page ||
        !pageInVram.offset || pageInVram.offset%page || pageInVram.offset>=vaLimit ||
        id.generation!=grant_.generation || id.instance!=in.slots.instanceVram ||
        id.userd!=in.slots.userdPoolVram+in.slots.channel*userdBytes ||
        id.channel!=grant_.channel || id.group!=grant_.group || id.runQueue!=grant_.runQueue ||
        id.root!=in.maps.training[vm::root] || id.tag!=in.tag || !queue_.matchesPages(in.maps))
        return false;
    if (a.ordinal<=in.routing->image.ordinal || !b.ordinal || b.ordinal!=a.ordinal+1 ||
        a.generation!=id.generation || a.generation!=b.generation ||
        a.ticket!=grant_.ticket || a.ticket!=b.ticket ||
        a.offset!=pageInVram.offset || a.offset!=b.offset ||
        !a.idle || !b.idle || !a.exclusive || !b.exclusive ||
        a.id>=fifo::lists || a.id!=b.id || a.queues!=b.queues || (a.queues&~3u) ||
        id.runQueue>1 || !(a.queues&(1u<<id.runQueue))) return false;
    if (!gr::inspect(in,base,overlay,workspace,bytes)) return false;
    for (unsigned i=0;i<page;++i)
        if (snapshot[i]!=(i<sizeof(base.runlist) ? base.runlist[i] : 0)) return false;
    if (queue_.checkQueue(id.root)!=kIOReturnSuccess) return false;

    // Pascal VRAM target is zero. Count entries, not bytes or channels.
    out={uint32_t(a.offset>>12),(a.id<<20)|2u};
    arm(out,b.ordinal);
    return true;
}

ChannelCommand Runlist::refuse() {
    if (serial_==queue_.serial_ && phase_==Phase::live && queue_.dispatch_==QueueBacking::Dispatch::online)
        queue_.dispatch_=QueueBacking::Dispatch::uncertain;
    phase_=Phase::failed;
    consumed_=true;
    return {Action::refused};
}

ChannelCommand Runlist::advance(const gr::Input &in,ChannelReading r,bool retiring) {
    using Dispatch=QueueBacking::Dispatch;
    const auto &b=queue_.identity_;
    if (phase_==Phase::idle || phase_==Phase::failed || phase_==Phase::done ||
        !serial_ || queue_.serial_!=serial_ || !queue_.claimed() ||
        !queue_.runlistAttempted_ || !arena_.contains(grant_,in) ||
        !queue_.matchesPages(in.maps) || b.tag!=in.tag) return refuse();
    const bool initial=phase_==Phase::prepared;
    const auto wanted=initial ? Dispatch::idle : phase_==Phase::live ? Dispatch::online : Dispatch::uncertain;
    if (queue_.dispatch_!=wanted || (initial && queue_.verified()) ||
        (phase_<Phase::live && !queue_.backing())) return refuse();
    auto c=transition(b,grant_.ticket,r,retiring);
    switch (c.action) {
    case Action::refused: return refuse();
    case Action::bind:
    case Action::stop: queue_.dispatch_=Dispatch::uncertain; break;
    case Action::online: queue_.dispatch_=Dispatch::online; break;
    case Action::released: queue_.dispatch_=Dispatch::idle; break;
    default: break;
    }
    return c;
}
}
