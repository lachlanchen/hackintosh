// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

namespace orchard {
// One interested provider and one synchronous qualification worker. A
// notification retires this boot's qualification, even after a later wake.
// No locks, polling or PCI access in the power callbacks.
class PowerDrain final {
    static constexpr uint64_t idle=0, busy=1, dead=2;
    // Values above dead are the start time (ns) of one deferred will-change.
    alignas(8) uint64_t state_=idle;

    bool replace(uint64_t &old,uint64_t value) {
        return __atomic_compare_exchange_n(&state_,&old,value,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
    }
public:
    static constexpr unsigned waitUs=500000;
    static constexpr uint64_t sendNs=uint64_t(waitUs)*500;
    PowerDrain()=default;
    PowerDrain(const PowerDrain &)=delete;
    PowerDrain &operator=(const PowerDrain &)=delete;

    bool enter() {
        uint64_t before=idle;
        return replace(before,busy);
    }
    bool running() const {
        return __atomic_load_n(&state_,__ATOMIC_ACQUIRE)==busy;
    }
    // Only for undoing a command issued inside this same open. Never
    // admit another read or enable while a notification is pending.
    template<class Clock> bool restoring(Clock now) const {
        const uint64_t before=__atomic_load_n(&state_,__ATOMIC_ACQUIRE);
        if (before==busy) return true;
        if (before<=dead) return false;
        const uint64_t end=now();
        return end>=before && end-before<sendNs &&
               __atomic_load_n(&state_,__ATOMIC_ACQUIRE)==before;
    }
    void retire() {
        __atomic_exchange_n(&state_,dead,__ATOMIC_ACQ_REL);
    }

    // Called once per power transition. In particular a duplicate will,
    // did-change or detach must not inherit a previous acknowledgement.
    unsigned will(uint64_t now) {
        uint64_t before=idle;
        while (before!=dead) {
            const bool defer=before==busy && now>dead && now<=UINT64_MAX-sendNs;
            if (replace(before,defer ? now : dead)) return defer ? waitUs : 0;
        }
        return 0;
    }

    enum class Exit { complete, interrupted, acknowledged, ackFailed, expired };
    // Called after the last unmap, PCI restoration and close. The worker
    // still owns a retained provider here. Allow half the interval for
    // delivery; never send an overdue ack to an unrelated later transition.
    template<class Clock,class Ack> Exit leave(Clock now,Ack ack) {
        uint64_t before=busy;
        if (replace(before,idle)) return Exit::complete;
        if (before<=dead) return Exit::interrupted;
        const uint64_t end=now();
        if (!replace(before,dead)) return Exit::interrupted;
        if (end<before || end-before>=sendNs) return Exit::expired;
        return ack() ? Exit::acknowledged : Exit::ackFailed;
    }

    // An IOKit ownership check can block. Keep cancellation open during
    // that check and sample again before committing this notification.
    // Only the acknowledgement itself belongs after the final exchange.
    template<class Clock,class Held,class Ack>
    Exit leaveChecked(Clock now,Held held,Ack ack) {
        uint64_t before=busy;
        if (replace(before,idle)) return Exit::complete;
        if (before<=dead) return Exit::interrupted;
        const auto start=now();
        const bool timely=start>=before && start-before<sendNs;
        const bool eligible=timely && __atomic_load_n(&state_,__ATOMIC_ACQUIRE)==before && held();
        const auto end=eligible ? now() : start;
        if (!replace(before,dead)) return Exit::interrupted;
        if (!timely || end<start || end-before>=sendNs) return Exit::expired;
        return eligible && ack() ? Exit::acknowledged : Exit::ackFailed;
    }
};
}
