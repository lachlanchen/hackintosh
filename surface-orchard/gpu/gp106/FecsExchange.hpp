// SPDX-License-Identifier: MIT
#pragma once
#include "GrWorkspace.hpp"
#include "Sec2Transport.hpp"

namespace orchard::pascal::gr::fecs {
using firmware::sec2boot::Stamp;

// Ordinal is a host-side correlation tag, not part of the Falcon protocol.
struct Request { uint32_t ordinal, clearMask, argument, method; };
struct Sizes { uint32_t context, zcull, perfmon; };
constexpr unsigned reserved = 0x80000;
struct Storage {
    channel::Slots slots;
    Reservation scratch;
    uint64_t scratchVA;
};
struct Binding { uint64_t pointer; uint32_t instance; };

// Serial, single-generation exchange. No I/O or polling loop. A caller
// must own both controllers and supply fresh, ordered observations.
class Session {
public:
    enum class State { initial, starting, ready, pending, sized, bound, saved, complete, failed };
    static constexpr uint64_t timeoutUs = 2000000;
    Session() = default;
    Session(const Session &) = delete;
    Session &operator=(const Session &) = delete;
    State state() const { return state_; }
    bool start(Stamp, firmware::sec2boot::Exchange &, uint32_t clearedMailbox);
    bool start(firmware::sec2boot::QueueTransport &transport, uint32_t clearedMailbox) {
        Stamp now{};
        if (state_!=State::initial || clearedMailbox || !transport.seal(now) ||
            !start(now,transport.exchange_,clearedMailbox)) {
            transport.cancel();
            return fail();
        }
        transport.state_=firmware::sec2boot::QueueTransport::State::transferred;
        return true;
    }
    bool request(Request &) const;
    bool published(Stamp, const Request &, uint32_t clearedMailbox);
    bool observe(Stamp, uint32_t ordinal, uint32_t mailbox);
    bool sizes(Sizes &) const;
    bool prepare(Stamp, const Storage &, Binding &);
    bool generated(Stamp, Binding observed);
    // The scratch readback includes the reserved prefix. The independent
    // second read backs the returned view. Both must be frozen by the owner.
    bool finish(Stamp, uint64_t clearedPointer, firmware::Bytes scratch,
                firmware::Bytes context, Input &in);
#ifdef ORCHARD_INSTANCE_WINDOW
    // Two host views of the same, exact physical context span. Neither
    // includes the preceding FECS scratch header and reserved region.
    bool finishRegion(Stamp, uint64_t clearedPointer, uint64_t vram,
                      firmware::Bytes first, firmware::Bytes second, Input &in);
#endif
    bool tick(Stamp);
    void cancel();
private:
#ifdef ORCHARD_INSTANCE_WINDOW
    bool finishViews(Stamp, uint64_t, firmware::Bytes, size_t prefix, firmware::Bytes, Input &);
#endif
    bool fail();
    void next(State);
    State state_ = State::initial;
    uint32_t ordinal_ = 0;
    uint64_t generation_ = 0, last_ = 0, since_ = 0;
    Sizes sizes_{};
    firmware::BankPlacement bank_{};
    Storage storage_{};
    Binding binding_{};
};
}
