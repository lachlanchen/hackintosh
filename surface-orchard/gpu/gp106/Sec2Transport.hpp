// SPDX-License-Identifier: MIT
#pragma once
#include "Sec2Exchange.hpp"

namespace orchard::pascal::gr::fecs { class Session; }

namespace orchard::firmware::sec2boot {
// The enclosing worker serializes threads. A synchronous port callback
// can still reenter it on that same thread. Only cancellation may nest.
class ControllerTurn final {
public:
    explicit ControllerTurn(bool &busy) : active_(busy ? nullptr : &busy) {
        if (active_) *active_=true;
    }
    ControllerTurn(const ControllerTurn &)=delete;
    ControllerTurn &operator=(const ControllerTurn &)=delete;
    ~ControllerTurn() { if (active_) *active_=false; }
    explicit operator bool() const { return active_!=nullptr; }
private:
    bool *active_;
};

// A separate, single-owner operation after authenticated startup. Queue
// bounds must be known independently of what the init message reports.
struct Lease {
    Stamp authenticatedAt;
    uint64_t ticket;
    BankPlacement bank;
    BootReport load;
    uint32_t start, limit;
    Window memory;
    Queues queues;
};
struct Permit {
    uint64_t generation, ticket, earliestUs, beforeUs;
};

// Relative to SEC2 only. No reset, interrupt, loader or instruction ports.
enum class Input : uint32_t {
    commandHead=0xa00, commandTail=0xa04, messageHead=0xa30, messageTail=0xa34,
    data=0x1c4, external=0xac4
};
enum class Output : uint32_t {
    commandHead=0xa00, messageTail=0xa34, dataMode=0x1c0, data=0x1c4,
    externalMode=0xac0, external=0xac4
};

class QueuePort {
    friend class QueueTransport;
    // The owner pins the exact signed firmware, bank, window, exclusive
    // queues, power and IRQ leases. It must recheck the permit under its
    // lock at each access and order posted writes before subsequent reads.
    virtual bool owned(const Lease &, Stamp &now)=0;
    virtual bool read(Permit, Input, uint32_t &)=0;
    virtual bool write(Permit, Output, uint32_t)=0;
protected:
    ~QueuePort()=default;
};

// Serial owner only. One step per event; no sleeps, spins or retries.
// A failed operation may have taken effect. Keep the reservation isolated
// until the board owner has independently quiesced both controllers.
class QueueTransport final {
public:
    enum class State { idle, init, send, waiting, complete, transferred, isolated };
    static constexpr unsigned maxSteps=512;
    static constexpr uint64_t totalUs=3*Exchange::queueUs+3*Exchange::replyUs;
    explicit QueueTransport(QueuePort &port) : port_(port) {}
    QueueTransport(const QueueTransport &)=delete;
    QueueTransport &operator=(const QueueTransport &)=delete;
    [[nodiscard]] bool begin(const Lease &);
    [[nodiscard]] bool step();
    void cancel();
    State state() const { return state_; }

private:
    friend class orchard::pascal::gr::fecs::Session;
    struct Snapshot { Cursor command, message; };
    QueuePort &port_;
    Lease lease_{};
    Exchange exchange_;
    Stamp now_{};
    State state_=State::idle;
    uint64_t expiry_=0;
    unsigned steps_=0;
    uint32_t head_=0, tail_=0, previous_=0;
    bool rewound_=false, arrived_=false, busy_=false;
    bool fail();
    bool check();
    void enter(State, uint64_t duration);
    Permit permit() const;
    bool read(Input, uint32_t &);
    bool write(Output, uint32_t);
    bool snapshot(Snapshot &);
    bool stable(const Snapshot &);
    bool pull(Queue, uint32_t, uint8_t *, unsigned);
    bool push(uint32_t, const uint8_t *, unsigned);
    bool message(uint32_t, uint8_t *, unsigned);
    bool acknowledge(uint32_t);
    bool init(const Snapshot &);
    bool send(const Snapshot &);
    bool receive(const Snapshot &);
    bool seal(Stamp &);
};
}
