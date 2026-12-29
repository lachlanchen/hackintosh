// SPDX-License-Identifier: MIT
#include "UserdWindow.hpp"
#include "Pramin.hpp"

namespace orchard::pascal::channel {
using pramin::window;
using pramin::selector;

UserdWindow::UserdWindow(WindowProvider &o,const frame::Arena &a,frame::Grant g,const gr::Input &in)
    :owner_(o),arena_(a),grant_(g),in_(in) {}

#ifdef ORCHARD_UPLOAD_PORT
bool UserdWindow::pin(const TrainingPins &p) {
    if (lost_ || state_!=State::fresh || pins_.generation || !p.sane() ||
        p.ticket!=grant_.ticket || p.generation!=grant_.generation ||
        p.channel!=grant_.channel || p.userd!=in_.slots.userdPoolVram+p.channel*userdBytes)
        return fail();
    pins_=p;
    return true;
}
#endif

bool UserdWindow::matches(const Binding &b) const {
    if (!arena_.contains(grant_,in_)) return false;
    const auto &s=in_.slots;
    return b.generation==grant_.generation && b.instance==s.instanceVram &&
           b.channel==grant_.channel && b.group==grant_.group && b.runQueue==grant_.runQueue &&
           b.root && b.root==in_.maps.training[vm::root] && b.fifo && b.fifo==in_.maps.fifoIOVA &&
           b.tag==in_.tag && b.userd==s.userdPoolVram+b.channel*userdBytes &&
           b.userd && !(b.userd%userdBytes) && b.userd<vaLimit && b.userd<s.vramBytes;
}

bool UserdWindow::selected(uint32_t value) const {
    if (lost_ || !owner_.current(id_,pages_)) return fail();
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    const uint32_t actual=pages_.selector.words[selector%page/4];
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    return (actual==value && owner_.current(id_,pages_)) || fail();
}

bool UserdWindow::change(uint32_t before,uint32_t after,SubmissionWindow deadline) {
    if (!selected(before) || !owner_.drain(id_,pages_,true) ||
        !selected(before) || !deadline.open(nowUs())) return fail();
    if (before!=after) {
        pages_.selector.words[selector%page/4]=after;
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
    }
    return (selected(after) && deadline.open(nowUs())) || fail();
}

bool UserdWindow::acquire(const Binding &id,UserdBlock &out) {
    if (state_!=State::fresh) return false;
    const SubmissionWindow deadline{nowUs(),Runlist::budgetUs};
    id_=id;
    state_=State::rejected;
#ifdef ORCHARD_UPLOAD_PORT
    if (lost_ || !pins_.generation || pins_.generation!=id.generation ||
        pins_.userd!=id.userd || pins_.channel!=id.channel) return false;
#endif
    if (!matches(id)) return false;
    state_=State::reserving;
    if (!owner_.reserve(id_,pages_) || pages_.generation!=id.generation ||
        pages_.ticket!=grant_.ticket || !pages_.selector.exact(selector&~(page-1)) ||
        !pages_.data.exact(pramin::aperturePage(id.userd)) || pages_.selector.words==pages_.data.words ||
        !matches(id) || !deadline.open(nowUs())) return false;
#ifdef ORCHARD_UPLOAD_PORT
    if (pages_.selector.words!=pins_.selector.words ||
        pages_.data.words!=pins_.at(id.userd)) return false;
#endif
    // This profile only borrows an idle, zero selector. Never restore
    // an arbitrary previous target or retry after ambiguous ownership.
    if (!change(0,window(id.userd),deadline)) return false;
    block_={pages_.data.words+(id.userd%page)/4,userdBytes,id.userd,id.generation,pages_.ticket};
    state_=State::mapped;
    if (!current(id,block_)) return false;
    out=block_;
    return true;
}

bool UserdWindow::current(const Binding &id,const UserdBlock &block) const {
    return state_==State::mapped && id==id_ && block.valid(id) &&
           block.words==block_.words && block.ticket==block_.ticket &&
           matches(id) && selected(window(id.userd));
}

bool UserdWindow::drainDeviceWrites(const Binding &id,const UserdBlock &block) {
    return (current(id,block) && owner_.drain(id_,pages_,false) && current(id,block)) || fail();
}

bool UserdWindow::revoke(const Binding &id) {
    if (!(id==id_) || lost_) return false;
    if (state_==State::mapped) {
        if (!matches(id) || !change(window(id.userd),0,{nowUs(),Runlist::budgetUs})) return fail();
    } else if (state_!=State::reserving && state_!=State::rejected) return false;
    if (state_!=State::rejected && !owner_.release(id_)) return fail();
    state_=State::closed;
    block_={};
    pages_={};
    return true;
}

void UserdWindow::isolate(const Binding &id) {
    if (!(id==id_) || state_==State::fresh || state_==State::closed || state_==State::isolated) return;
    state_=State::isolated;
    owner_.isolate(id_);
}

bool UserdWindow::resetConfirmed(const Binding &id) const {
    return state_==State::isolated && id==id_ && owner_.resetConfirmed(id_);
}
}
