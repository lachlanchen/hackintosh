// SPDX-License-Identifier: MIT
#include "UserdPort.hpp"

namespace orchard::pascal::channel {
static_assert(__BYTE_ORDER__==__ORDER_LITTLE_ENDIAN__ && userdBytes==512);
static_assert(gpGet==0x88 && gpPut==0x8c && steps+1<entries);

UserdPort::UserdPort(QueueBacking &q,EngineOwner &owner)
    :queue_(q),engine_(owner),id_(q.identity_),serial_(q.serial_) {}

uint64_t UserdPort::monotonicUs() const { return engine_.nowUs(); }

bool UserdPort::matches(const Binding &b) const {
    return b.generation==id_.generation && b.root==id_.root && b.fifo==id_.fifo &&
           b.instance==id_.instance && b.userd==id_.userd && b.channel==id_.channel &&
           b.group==id_.group && b.runQueue==id_.runQueue && b.tag==id_.tag;
}

bool UserdPort::active() const {
    return !failed_ && state_==State::live && queue_.serial_==serial_ && queue_.ready() &&
           queue_.claimed() && queue_.backing() && queue_.backing()->rootIOVA()==id_.root &&
           engine_.current(id_,block_);
}

bool UserdPort::bind(const Binding &b) {
    if (state_!=State::fresh || failed_ || !matches(b) || !serial_ || !id_.generation ||
        !id_.root || !id_.userd || (id_.userd&(userdBytes-1)) || queue_.serial_!=serial_ ||
        !queue_.claimed() || queue_.verified() || queue_.checkQueue(id_.root)!=kIOReturnSuccess)
        return reject();

    state_=State::acquiring;
    UserdBlock view{};
    if (!engine_.acquire(id_,view)) return reject();
    const auto base=reinterpret_cast<uintptr_t>(view.words);
    if (!base || (base & (userdBytes-1)) || base>~uintptr_t(0)-userdBytes ||
        view.length!=userdBytes || view.vram!=id_.userd || !view.ticket ||
        view.generation!=id_.generation) return reject();
    block_=view;
    state_=State::live;
    uint32_t put=0,get=0;
    if (!readCursor(id_,gpPut,put) || put || !readCursor(id_,gpGet,get) || get)
        return reject();
    return true;
}

bool UserdPort::readCursor(const Binding &b,unsigned offset,uint32_t &word) const {
    if ((offset!=gpGet && offset!=gpPut) || !matches(b) || !active()) return reject();
    const uint32_t value=block_.words[offset/4];
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if (value>steps+1 || !active()) return reject();
    word=value;
    return true;
}

bool UserdPort::publish(const Binding &b,unsigned offset,uint32_t before,uint32_t after,
                        SubmissionWindow window) {
    const unsigned index=put_ ? put_-1 : 0;
    const uint64_t start=monotonicUs();
    if (offset!=gpPut || !matches(b) || before!=put_ || after!=index+2 || index>=steps ||
        window.duration>TrainingRun::stepUs || !window.open(start) || !active() ||
        index!=queue_.verified() || !queue_.drainRing(id_.root) || !active() ||
        !engine_.drainDeviceWrites(id_,block_)) return reject();

    // A slow synchronization can outlive the command or ownership window.
    uint32_t first=0,get=0,last=0;
    if (!readCursor(b,gpPut,first) || first!=before || !readCursor(b,gpGet,get) ||
        get!=before || !readCursor(b,gpPut,last) || last!=before) return reject();
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    const uint64_t ready=monotonicUs();
    if (ready<start || !window.open(ready)) return reject();

    // Exactly one possible store. A changed ticket, timeout or unconfirmed
    // readback after this point is ambiguous and must never be retried.
    block_.words[gpPut/4]=after;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    put_=after;
    if (!readCursor(b,gpPut,last) || last!=after) return reject();
    const uint64_t end=monotonicUs();
    if (end<ready || !window.open(end)) return reject();
    return true;
}

bool UserdPort::stopAndInvalidate(const Binding &b) {
    if (state_==State::fresh && failed_) {
        state_=State::released; // binding rejected before attempting any acquisition
        return true;
    }
    if (!matches(b) || (state_!=State::live && state_!=State::acquiring)) return false;
    state_=State::stopping;
    if (!engine_.revoke(id_) || queue_.pinned()) return false;
    block_={};
    state_=State::released;
    return true;
}

void UserdPort::quarantine(const Binding &b) {
    if (!matches(b) || state_==State::released || state_==State::isolated) return;
    state_=State::isolated;
    engine_.isolate(id_);
}

bool UserdPort::independentlyReset(const Binding &b) const {
    return state_==State::isolated && matches(b) && engine_.resetConfirmed(id_);
}
}
