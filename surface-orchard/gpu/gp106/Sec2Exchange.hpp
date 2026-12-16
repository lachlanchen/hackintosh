#pragma once
#include "FirmwareBank.hpp"

namespace orchard::firmware::sec2boot {

// Values are supplied by a future single-owner transport. Never infer a
// Falcon memory window, device lifetime or successful boot from the PCI ID.
struct Stamp { uint64_t generation, us; };
struct Window { uint32_t base, bytes; };
struct Cursor { uint32_t head, tail; };
struct BootReport {
    uint64_t elapsedUs;
    uint32_t mailbox;
    bool halted;
};
struct Queue { uint32_t base, end; uint8_t index; };
struct Queues { Queue command, message; };

struct Submission {
    uint32_t address, nextHead;
    bool rewind;
    uint8_t marker[4], command[16];
};
struct Delivery { uint32_t address, nextTail; };

bool reportMatches(const BootReport &report, bool unloading);
bool regionMatches(BankPlacement placement, uint32_t start, uint32_t limit);
bool validQueues(Queues queues, Window window);
bool parseQueues(Bytes init, Window window, Queues &out);
bool reservation(Queue queue, Cursor cursor, uint32_t &address, bool &rewind);
bool delivery(Queue queue, Cursor cursor, Delivery &out);

// One generation, one producer and one outstanding request. Each write
// or consume must be acknowledged before the next operation is offered.
// This codec never accesses a register and cannot mark a GPU operational.
class Exchange {
public:
    enum class State { initial, ready, staged, waiting, consuming, complete, claimed, failed };
    static constexpr uint64_t replyUs = 1000000, queueUs = 2000000;
    Exchange() = default;
    Exchange(const Exchange &) = delete;
    Exchange &operator=(const Exchange &) = delete;
    bool begin(Stamp now, const BootReport &load, BankPlacement placement,
               uint32_t start, uint32_t limit, Bytes init, Window window);
    bool stage(Stamp now, Cursor command, Cursor message, Submission &out);
    bool published(Stamp now, uint32_t newHead);
    bool response(Stamp now, Cursor message, uint32_t address, Bytes reply, uint32_t &newTail);
    bool consumed(Stamp now, uint32_t newTail);
    // The completed pair is good for one handoff on this generation only.
    bool claim(Stamp now, BankPlacement &bank);
    bool tick(Stamp now);
    void cancel();
    State state() const { return state_; }
    Queues queues() const { return queues_; }

private:
    bool fail();
    bool check(Stamp now, State expected);
    State state_ = State::initial;
    Queues queues_{};
    BankPlacement bank_{};
    uint64_t generation_ = 0, last_ = 0, since_ = 0;
    uint32_t head_ = 0, tail_ = 0;
    uint8_t sequence_ = 0;
    Falcon target_ = Falcon::fecs;
};
}
