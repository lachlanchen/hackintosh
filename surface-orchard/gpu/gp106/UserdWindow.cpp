// SPDX-License-Identifier: MIT
#include "UserdWindow.hpp"

namespace orchard::pascal::channel {
namespace {
constexpr uint32_t control=0x1700, aperture=0x700000;
constexpr uint64_t span=1u<<20;
static_assert(page==4096 && userdBytes==512 && __BYTE_ORDER__==__ORDER_LITTLE_ENDIAN__);

bool exactWindow(FifoPage p,uint64_t offset) {
    const auto base=reinterpret_cast<uintptr_t>(p.words);
    return base && !(base%page) && base<=~uintptr_t(0)-page &&
           p.length==page && p.barOffset==offset;
}

// Align to a whole MiB. The register encodes bits 39:16, not a page
// number. Bits selecting non-VRAM targets must always be zero.
uint32_t window(uint64_t userd) { return uint32_t((userd&~(span-1))>>16); }
}

UserdWindow::UserdWindow(WindowProvider &o,const frame::Arena &a,frame::Grant g,const gr::Input &in)
    :owner_(o),arena_(a),grant_(g),in_(in) {}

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
    const uint32_t actual=pages_.selector.words[control%page/4];
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    return (actual==value && owner_.current(id_,pages_)) || fail();
}

bool UserdWindow::change(uint32_t before,uint32_t after,SubmissionWindow deadline) {
    if (!selected(before) || !owner_.drain(id_,pages_,true) ||
        !selected(before) || !deadline.open(nowUs())) return fail();
    if (before!=after) {
        pages_.selector.words[control%page/4]=after;
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
    }
    return (selected(after) && deadline.open(nowUs())) || fail();
}

bool UserdWindow::acquire(const Binding &id,UserdBlock &out) {
    if (state_!=State::fresh) return false;
    const SubmissionWindow deadline{nowUs(),Runlist::budgetUs};
    id_=id;
    state_=State::rejected;
    if (!matches(id)) return false;
    state_=State::reserving;
    const auto offset=aperture+(id.userd&(span-page));
    if (!owner_.reserve(id_,pages_) || pages_.generation!=id.generation ||
        pages_.ticket!=grant_.ticket || !exactWindow(pages_.selector,control&~(page-1)) ||
        !exactWindow(pages_.data,offset) || pages_.selector.words==pages_.data.words ||
        !matches(id) || !deadline.open(nowUs())) return false;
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
