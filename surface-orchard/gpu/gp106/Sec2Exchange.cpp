#include "Sec2Exchange.hpp"

namespace orchard::firmware::sec2boot {
namespace {
constexpr uint32_t packet = 16, marker = 4;
constexpr uint32_t emem = 0x01000000;

uint32_t half(const uint8_t *p) {
    return uint32_t(p[0]) | uint32_t(p[1]) << 8;
}
uint32_t word(const uint8_t *p) {
    return half(p) | half(p+2) << 16;
}

bool valid(Queue q) {
    // Only index zero on both independent queues is reviewed here.
    return !q.index && !(q.base % 4) && !(q.end % 4) &&
           q.end > q.base && q.end-q.base >= 2*(packet+marker);
}

bool within(Queue q, Cursor c) {
    return valid(q) && !(c.head % 4) && !(c.tail % 4) &&
           c.head >= q.base && c.tail >= q.base && c.head <= q.end && c.tail <= q.end;
}
}

bool reportMatches(const BootReport &r, bool unloading) {
    return r.halted && r.elapsedUs < 2000000 && r.mailbox == (unloading ? 0x1du : 0u);
}

bool regionMatches(BankPlacement r, uint32_t start, uint32_t limit) {
    if (!r.valid()) return false;
    // For our aligned banks, require both the GM200 and GP106 page
    // interpretations to agree. Ignore only the low selector nibble.
    // The limit denotes the beginning of the final 128 KiB.
    return (uint64_t(start & ~15u) << 8) == r.shadowStart + Plan::bankBytes &&
           (uint64_t(limit & ~15u) << 8) + 0x20000 == r.shadowStart + r.allocationBytes;
}

bool validQueues(Queues q, Window w) {
    if ((w.base && w.base != emem) || !w.bytes || w.bytes > 65536 || w.bytes % 4)
        return false;
    return valid(q.command) && valid(q.message) &&
           q.command.base >= w.base && q.command.end <= w.base+w.bytes &&
           q.message.base >= w.base && q.message.end <= w.base+w.bytes &&
           (q.command.end <= q.message.base || q.message.end <= q.command.base);
}

bool parseQueues(Bytes init, Window w, Queues &out) {
    if (!init.p || init.size != 32 || init.p[0] != 1 || init.p[1] != init.size ||
        init.p[4] != 0 || init.p[5] != 2) return false;
    Queues q{};
    for (unsigned i=0; i<2; ++i) {
        const uint8_t *info = init.p+8+i*8;
        uint32_t offset = word(info), size = half(info+4);
        if (info[7] > 1 || !size || size > UINT32_MAX-offset) return false;
        Queue &slot = info[7] ? q.message : q.command;
        if (slot.end) return false;
        slot = {offset, offset+size, info[6]};
    }
    if (!validQueues(q,w)) return false;
    out = q;
    return true;
}

bool reservation(Queue q, Cursor c, uint32_t &address, bool &rewind) {
    if (!within(q,c) || c.head == q.end || c.tail == q.end) return false;
    bool wrap = c.head >= c.tail && q.end-c.head < packet+marker;
    const uint32_t at = wrap ? q.base : c.head;
    if ((wrap || at < c.tail) && c.tail-at <= packet) return false;
    address = at;
    rewind = wrap;
    return true;
}

bool delivery(Queue q, Cursor c, Delivery &out) {
    if (!within(q,c) || c.head == c.tail) return false;
    const uint32_t at = c.head < c.tail ? q.base : c.tail;
    // Exclusive exchange: reject a truncated message or an unexpected second one.
    if (c.head-at != packet) return false;
    out = {at, c.head};
    return true;
}

bool Exchange::fail() {
    state_ = State::failed;
    return false;
}

void Exchange::cancel() {
    fail();
}

bool Exchange::tick(Stamp now) {
    const bool active = state_ == State::ready || state_ == State::staged ||
                        state_ == State::waiting || state_ == State::consuming;
    const uint64_t bound = state_ == State::ready || state_ == State::staged ? queueUs : replyUs;
    if (!active || generation_ != now.generation || now.us < last_ ||
        now.us-since_ >= bound) return fail();
    last_ = now.us;
    return true;
}

bool Exchange::check(Stamp now, State expected) {
    if (state_ != expected) return fail();
    return tick(now);
}

bool Exchange::begin(Stamp now, const BootReport &load, BankPlacement placement, uint32_t start,
                     uint32_t limit, Bytes init, Window window) {
    if (state_ != State::initial || !now.generation || !reportMatches(load,false) ||
        !regionMatches(placement, start, limit) || !parseQueues(init, window, queues_))
        return fail();
    state_ = State::ready;
    generation_ = now.generation;
    bank_ = placement;
    last_ = since_ = now.us;
    sequence_ = uint8_t(2*(now.generation & 7));
    return true;
}

bool Exchange::stage(Stamp now, Cursor cmd, Cursor msg, Submission &out) {
    if (!check(now, State::ready)) return false;
    Submission s{};
    if (!within(queues_.message,msg) || msg.head != msg.tail || cmd.head != cmd.tail ||
        (target_ == Falcon::gpccs && (cmd.head != head_ || msg.tail != tail_)) ||
        !reservation(queues_.command,cmd,s.address,s.rewind)) return fail();
    if (s.rewind) s.marker[1] = marker;
    s.nextHead = s.address+packet;
    s.command[0] = 8;        // GP102 SEC2 ACR, not the later v2 unit.
    s.command[1] = packet;
    s.command[2] = 3;        // Completion status and interrupt.
    s.command[3] = sequence_;
    s.command[12] = uint8_t(target_);
    out = s;
    head_ = s.nextHead;
    tail_ = msg.tail;
    state_ = State::staged;
    return true;
}

bool Exchange::published(Stamp now, uint32_t newHead) {
    if (!check(now, State::staged) || head_ != newHead) return fail();
    since_ = now.us;
    state_ = State::waiting;
    return true;
}

bool Exchange::response(Stamp now, Cursor msg, uint32_t address, Bytes reply, uint32_t &newTail) {
    Delivery d{};
    if (!check(now, State::waiting) || msg.tail != tail_ || !delivery(queues_.message,msg,d) ||
        address != d.address || !reply.p || reply.size != packet ||
        reply.p[0] != 8 || reply.p[1] != packet || reply.p[3] != sequence_ ||
        reply.p[4] != 0 || !reply.is(8,0) || !reply.is(12,uint32_t(target_))) return fail();
    tail_ = newTail = d.nextTail;
    state_ = State::consuming;
    return true;
}

bool Exchange::consumed(Stamp now, uint32_t newTail) {
    if (!check(now, State::consuming) || newTail != tail_) return fail();
    if (target_ == Falcon::fecs) {
        target_ = Falcon::gpccs;
        ++sequence_;
        state_ = State::ready;
        since_ = now.us;
    } else {
        state_ = State::complete;
    }
    return true;
}

bool Exchange::claim(Stamp now, BankPlacement &bank) {
    if (state_ != State::complete || now.generation != generation_ ||
        now.us < last_ || now.us-last_ >= replyUs) return fail();
    bank = bank_;
    state_ = State::claimed;
    return true;
}
}
