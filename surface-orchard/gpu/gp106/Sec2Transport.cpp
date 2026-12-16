// SPDX-License-Identifier: MIT
#include "Sec2Transport.hpp"

namespace orchard::firmware::sec2boot {
namespace {
bool same(Queue a, Queue b) {
    return a.base==b.base && a.end==b.end && a.index==b.index;
}
bool same(Cursor a, Cursor b) { return a.head==b.head && a.tail==b.tail; }
bool contains(Queue q, uint32_t at, unsigned size) {
    return !(at%4) && !(size%4) && at>=q.base && at<=q.end && size<=q.end-at;
}
bool equal(const uint8_t *a, const uint8_t *b, unsigned size) {
    for (unsigned i=0; i<size; ++i)
        if (a[i]!=b[i]) return false;
    return true;
}
}

bool QueueTransport::fail() {
    if (state_!=State::transferred) {
        exchange_.cancel();
        state_=State::isolated;
    }
    return false;
}

void QueueTransport::cancel() { fail(); }

bool QueueTransport::begin(const Lease &lease) {
    ControllerTurn turn(busy_);
    if (!turn || state_!=State::idle || !lease.ticket || !lease.authenticatedAt.generation ||
        !lease.authenticatedAt.us || lease.authenticatedAt.us>UINT64_MAX-totalUs ||
        !reportMatches(lease.load,false) || !regionMatches(lease.bank,lease.start,lease.limit) ||
        !validQueues(lease.queues,lease.memory)) return fail();
    lease_=lease;
    now_=lease.authenticatedAt;
    enter(State::init,Exchange::queueUs);
    return check() || fail();
}

void QueueTransport::enter(State next, uint64_t duration) {
    state_=next;
    const uint64_t end=lease_.authenticatedAt.us+totalUs;
    expiry_=duration<end-now_.us ? now_.us+duration : end;
}

bool QueueTransport::check() {
    Stamp s{};
    // Do not issue a post-I/O ownership callback after the port stopped us.
    const State before=state_;
    if (!busy_ || before==State::isolated || before==State::transferred ||
        !port_.owned(lease_,s) || state_!=before || s.generation!=now_.generation ||
        s.us<now_.us || s.us>=expiry_) return false;
    now_=s;
    return true;
}

Permit QueueTransport::permit() const {
    return {now_.generation,lease_.ticket,now_.us,expiry_};
}

bool QueueTransport::read(Input reg, uint32_t &value) {
    return check() && port_.read(permit(),reg,value) && check();
}

bool QueueTransport::write(Output reg, uint32_t value) {
    return check() && port_.write(permit(),reg,value) && check();
}

bool QueueTransport::snapshot(Snapshot &s) {
    const auto &q=lease_.queues;
    return read(Input::commandHead,s.command.head) && read(Input::commandTail,s.command.tail) &&
           read(Input::messageHead,s.message.head) && read(Input::messageTail,s.message.tail) &&
           contains(q.command,s.command.head,4) && contains(q.command,s.command.tail,4) &&
           contains(q.message,s.message.head,0) && contains(q.message,s.message.tail,0);
}

bool QueueTransport::stable(const Snapshot &initial) {
    Snapshot s{};
    return snapshot(s) && same(s.command,initial.command) && same(s.message,initial.message);
}

bool QueueTransport::pull(Queue q, uint32_t at, uint8_t *bytes, unsigned size) {
    const uint32_t base=lease_.memory.base;
    if (!contains(q,at,size) || !write(base ? Output::externalMode : Output::dataMode,
                                      (1u<<25)|(at-base))) return false;
    for (unsigned i=0; i<size; i+=4) {
        uint32_t word=0;
        if (!read(base ? Input::external : Input::data,word)) return false;
        for (unsigned j=0; j<4; ++j) bytes[i+j]=uint8_t(word>>(8*j));
    }
    return true;
}

bool QueueTransport::push(uint32_t at, const uint8_t *bytes, unsigned size) {
    const auto q=lease_.queues.command;
    const uint32_t base=lease_.memory.base;
    uint8_t echo[16]{};
    if (size>sizeof(echo) || !contains(q,at,size) ||
        !write(base ? Output::externalMode : Output::dataMode,(1u<<24)|(at-base))) return false;
    for (unsigned i=0; i<size; i+=4) {
        uint32_t word=0;
        for (unsigned j=0; j<4; ++j) word|=uint32_t(bytes[i+j])<<(8*j);
        if (!write(base ? Output::external : Output::data,word)) return false;
    }
    return pull(q,at,echo,size) && equal(bytes,echo,size);
}

bool QueueTransport::message(uint32_t at, uint8_t *bytes, unsigned size) {
    const auto q=lease_.queues.message;
    // Init is one fixed record. Subsequent messages have a separate
    // header read; never let a length from the controller drive I/O.
    if (size==32) return pull(q,at,bytes,size);
    return size==16 && pull(q,at,bytes,4) && bytes[0]==8 && bytes[1]==16 &&
           pull(q,at+4,bytes+4,12);
}

bool QueueTransport::acknowledge(uint32_t next) {
    return write(Output::messageTail,next) && read(Input::messageTail,tail_) && tail_==next;
}

bool QueueTransport::init(const Snapshot &s) {
    const auto &q=lease_.queues;
    if (s.command.head!=s.command.tail || s.message.tail!=q.message.base) return false;
    if (s.message.head==s.message.tail) return true;
    uint8_t first[32]{}, second[32]{};
    if (s.message.head!=q.message.base+sizeof(first) ||
        !message(s.message.tail,first,sizeof(first)) ||
        !message(s.message.tail,second,sizeof(second)) || !equal(first,second,sizeof(first)) ||
        !stable(s) || !exchange_.begin(now_,lease_.load,lease_.bank,lease_.start,lease_.limit,
                                       {first,sizeof(first)},lease_.memory)) return false;
    const auto actual=exchange_.queues();
    const uint64_t accepted=now_.us;
    if (!same(actual.command,q.command) || !same(actual.message,q.message) ||
        !acknowledge(s.message.head)) return false;
    head_=s.command.head;
    enter(State::send,Exchange::queueUs-(now_.us-accepted));
    return true;
}

bool QueueTransport::send(const Snapshot &s) {
    Submission cmd{};
    if (s.command.head!=head_ || s.message.tail!=tail_ ||
        !exchange_.stage(now_,s.command,s.message,cmd) || !stable(s)) return false;
    if (cmd.rewind && !push(s.command.head,cmd.marker,sizeof(cmd.marker))) return false;
    if (!push(cmd.address,cmd.command,sizeof(cmd.command))) return false;
    uint8_t echo[4]{};
    if (cmd.rewind && (!pull(lease_.queues.command,s.command.head,echo,sizeof(echo)) ||
                       !equal(echo,cmd.marker,sizeof(echo)))) return false;
    if (!stable(s)) return false;
    // A fast controller may already have consumed this command by the
    // time the head is read back. Only the host owns the head.
    if (!write(Output::commandHead,cmd.nextHead) || !read(Input::commandHead,head_) ||
        !exchange_.published(now_,head_)) return false;
    previous_=s.command.head;
    rewound_=cmd.rewind;
    arrived_=false;
    enter(State::waiting,Exchange::replyUs);
    return true;
}

bool QueueTransport::receive(const Snapshot &s) {
    if (s.command.head!=head_ || s.message.tail!=tail_ || !exchange_.tick(now_)) return false;
    Delivery d{};
    const bool empty=s.message.head==tail_;
    if ((empty && arrived_) || (!empty && !delivery(lease_.queues.message,s.message,d)))
        return false;
    arrived_=!empty;
    if (s.command.tail!=head_) {
        if (s.command.tail==previous_) return true;
        if (!rewound_ || s.command.tail!=lease_.queues.command.base) return false;
        previous_=s.command.tail;
        rewound_=false;
        return true;
    }
    previous_=head_;
    rewound_=false;
    if (empty) return true;
    uint8_t first[16]{}, second[16]{};
    uint32_t next=0;
    if (!message(d.address,first,sizeof(first)) || !message(d.address,second,sizeof(second)) ||
        !equal(first,second,sizeof(first)) || !stable(s) ||
        !exchange_.response(now_,s.message,d.address,{first,sizeof(first)},next) ||
        !acknowledge(next) || !exchange_.consumed(now_,tail_)) return false;
    if (exchange_.state()==Exchange::State::complete) enter(State::complete,Exchange::replyUs);
    else enter(State::send,Exchange::queueUs);
    return true;
}

bool QueueTransport::step() {
    ControllerTurn turn(busy_);
    if (!turn || (state_!=State::init && state_!=State::send && state_!=State::waiting) ||
        steps_>=maxSteps) return fail();
    ++steps_;
    Snapshot s{};
    if (!snapshot(s)) return fail();
    if (state_==State::init) return init(s) || fail();
    if (state_==State::send) return send(s) || fail();
    return receive(s) || fail();
}

bool QueueTransport::seal(Stamp &out) {
    Snapshot s{};
    ControllerTurn turn(busy_);
    if (!turn || state_!=State::complete || !snapshot(s) || !stable(s) ||
        s.command.head!=head_ || s.command.tail!=head_ ||
        s.message.head!=tail_ || s.message.tail!=tail_) return fail();
    out=now_;
    return true;
}
}
