// SPDX-License-Identifier: MIT
#include "FecsExchange.hpp"
#include "StatusWord.hpp"

namespace orchard::pascal::gr::fecs {
namespace {
bool apart(uint64_t a, size_t n, uint64_t b, size_t m) {
    return a < b ? b-a >= n : a-b >= m;
}

bool valid(const Storage &s, firmware::BankPlacement bank, unsigned bytes) {
    const auto &c = s.slots;
    const auto r = s.scratch;
    const auto size = reserved + ((bytes+page-1) & ~(page-1));
    if (!channel::validSlots(c) || bank.memoryLimit != c.vramBytes ||
        !r.offset || r.offset >= c.vramBytes || r.bytes != size ||
        size > c.vramBytes-r.offset || ((r.offset|s.scratchVA)&(page-1))) return false;
    // A separate directory branch from the channel, its GR overlay and FIFO.
    constexpr uint64_t branch = uint64_t(1) << 29;
    if (!s.scratchVA || s.scratchVA >= vaLimit || size > vaLimit-s.scratchVA ||
        !apart(s.scratchVA,size,vm::arena.gpuBase & ~(branch-1),branch)) return false;
    const size_t pool = c.capacity*channel::userdBytes;
    const auto start = bank.shadowStart, length = bank.allocationBytes;
    return apart(r.offset,size,c.instanceVram,page) && apart(r.offset,size,c.userdPoolVram,pool) &&
           apart(start,length,r.offset,size) && apart(start,length,c.instanceVram,page) &&
           apart(start,length,c.userdPoolVram,pool);
}

bool compatible(const Input &in, const Storage &s, firmware::BankPlacement bank, unsigned bytes) {
    const auto &a = s.slots;
    const auto &b = in.slots;
    if (a.instanceVram!=b.instanceVram || a.vramBytes!=b.vramBytes || a.userdPoolVram!=b.userdPoolVram ||
        a.capacity!=b.capacity || a.channel!=b.channel || a.group!=b.group || a.runQueue!=b.runQueue ||
        in.golden.data || in.golden.bytes || in.golden.discoveredBytes || !in.routing ||
        in.routing->image.generation!=in.generation ||
        !consistent(in.routing->first,in.routing->second,in.routing->image)) return false;
    Workspace w;
    auto r = in.reservation;
    return workspace(in.routing->image.topology,bytes,w) && r.bytes==w.bytes &&
           r.offset && !(r.offset & (page-1)) && r.offset<a.vramBytes &&
           r.bytes<=a.vramBytes-r.offset && apart(r.offset,r.bytes,a.instanceVram,page) &&
           apart(r.offset,r.bytes,a.userdPoolVram,a.capacity*channel::userdBytes) &&
           apart(r.offset,r.bytes,s.scratch.offset,s.scratch.bytes) &&
           apart(r.offset,r.bytes,bank.shadowStart,bank.allocationBytes);
}

#ifdef ORCHARD_INSTANCE_WINDOW
bool matches(firmware::Bytes scratch, size_t prefix, firmware::Bytes copy, size_t n) {
#else
bool matches(firmware::Bytes scratch, firmware::Bytes copy, size_t n) {
    constexpr size_t prefix=reserved;
#endif
    const auto a = reinterpret_cast<uintptr_t>(scratch.p), b = reinterpret_cast<uintptr_t>(copy.p);
    if (!a || !b || scratch.size != prefix+n || copy.size != n ||
        a > UINTPTR_MAX-scratch.size || b > UINTPTR_MAX-n || !apart(a,scratch.size,b,n)) return false;
    bool nonzero=false, nonFF=false;
    for (size_t i=0; i<n; ++i) {
        if (scratch.p[prefix+i]!=copy.p[i]) return false;
        if (i>=0x100) { nonzero |= copy.p[i]!=0; nonFF |= copy.p[i]!=0xff; }
    }
    return nonzero && nonFF;
}
}

bool Session::fail() {
    state_ = State::failed;
    return false;
}

void Session::cancel() {
    fail();
}

void Session::next(State state) {
    state_ = state;
    since_ = last_;
}

bool Session::tick(Stamp now) {
    if (state_ == State::initial || state_ == State::failed || state_ == State::complete ||
        now.generation != generation_ || now.us < last_ || now.us-since_ >= timeoutUs)
        return fail();
    last_ = now.us;
    return true;
}

bool Session::start(Stamp now, firmware::sec2boot::Exchange &boot, uint32_t cleared) {
    if (state_ != State::initial || !boot.claim(now,bank_) || cleared) return fail();
    generation_ = now.generation;
    last_ = now.us;
    next(State::starting);
    return true;
}

bool Session::request(Request &out) const {
    if (state_ != State::ready) return false;
    switch (ordinal_) {
    case 1: out = {1, UINT32_MAX, 0x7fffffff, 0x21}; break;
    case 2: out = {2, UINT32_MAX, 0, 0x10}; break;
    case 3: out = {3, UINT32_MAX, 0, 0x16}; break;
    case 4: out = {4, UINT32_MAX, 0, 0x25}; break;
    case 5: out = {5, 0x30, binding_.instance, 3}; break;
    case 6: out = {6, 0x03, binding_.instance, 9}; break;
    default: return false;
    }
    return true;
}

bool Session::published(Stamp now, const Request &q, uint32_t cleared) {
    Request expected;
    if (!tick(now) || !request(expected) || q.ordinal != expected.ordinal ||
        q.method != expected.method || q.argument != expected.argument ||
        q.clearMask != expected.clearMask || !mmio::readable(cleared) ||
        (cleared & expected.clearMask)) return fail();
    if (ordinal_ == 1) {
        // Watchdog configuration has no reply.
        ++ordinal_;
        next(State::ready);
    } else next(State::pending);
    return true;
}

bool Session::observe(Stamp now, uint32_t ordinal, uint32_t mailbox) {
    if (!tick(now) || ordinal != ordinal_ || !mmio::readable(mailbox)) return fail();
    if (state_ == State::starting) {
        if (!mailbox) return true;
        if (mailbox != 1) return fail();
        ++ordinal_;
        next(State::ready);
    } else if (state_ != State::pending) return fail();
    else if (ordinal_ <= 4) {
        if (!mailbox) return true;
        if (mailbox > maxContext || (mailbox&3) || (ordinal_==2 && mailbox<page)) return fail();
        if (ordinal_==2) sizes_.context = mailbox;
        else if (ordinal_==3) sizes_.zcull = mailbox;
        else sizes_.perfmon = mailbox;
        ++ordinal_;
        next(ordinal_==5 ? State::sized : State::ready);
    } else {
        const unsigned flag = ordinal_==5 ? 0x10 : 1;
        if (mailbox & (flag<<1)) return fail();
        if (mailbox & flag) next(ordinal_==5 ? State::bound : State::saved);
    }
    return true;
}

bool Session::sizes(Sizes &out) const {
    if (ordinal_<5 || state_==State::failed) return false;
    out = sizes_;
    return true;
}

bool Session::prepare(Stamp now, const Storage &s, Binding &out) {
    if (!tick(now) || state_!=State::sized || !valid(s,bank_,sizes_.context)) return fail();
    binding_ = {(s.scratchVA+reserved)|4, 0x80000000u | uint32_t(s.slots.instanceVram>>12)};
    storage_ = s;
    out = binding_;
    next(State::ready);
    return true;
}

bool Session::generated(Stamp now, Binding observed) {
    if (!tick(now) || state_!=State::bound || observed.pointer!=binding_.pointer ||
        observed.instance!=binding_.instance) return fail();
    ++ordinal_;
    next(State::ready);
    return true;
}

#ifdef ORCHARD_INSTANCE_WINDOW
bool Session::finish(Stamp now, uint64_t pointer, firmware::Bytes scratch,
                     firmware::Bytes context, Input &in) {
    return finishViews(now,pointer,scratch,reserved,context,in);
}

bool Session::finishRegion(Stamp now, uint64_t pointer, uint64_t vram,
                           firmware::Bytes first, firmware::Bytes second, Input &in) {
    const auto r=storage_.scratch;
    if (r.bytes<=reserved || r.offset>UINT64_MAX-r.bytes ||
        vram!=r.offset+reserved || sizes_.context>r.bytes-reserved) return fail();
    return finishViews(now,pointer,first,0,second,in);
}

bool Session::finishViews(Stamp now, uint64_t pointer, firmware::Bytes scratch, size_t prefix,
                          firmware::Bytes context, Input &in) {
#else
bool Session::finish(Stamp now, uint64_t pointer, firmware::Bytes scratch,
                     firmware::Bytes context, Input &in) {
#endif
    auto address = reinterpret_cast<uintptr_t>(&in);
    if (!tick(now) || state_!=State::saved || pointer || in.generation!=generation_ ||
        !compatible(in,storage_,bank_,sizes_.context) ||
        !apart(address,sizeof(in),reinterpret_cast<uintptr_t>(scratch.p),scratch.size) ||
        !apart(address,sizeof(in),reinterpret_cast<uintptr_t>(context.p),context.size) ||
#ifdef ORCHARD_INSTANCE_WINDOW
        !matches(scratch,prefix,context,sizes_.context)) return fail();
#else
        !matches(scratch,context,sizes_.context)) return fail();
#endif
    in.golden = {context.p, context.size, sizes_.context};
    next(State::complete);
    return true;
}
}
