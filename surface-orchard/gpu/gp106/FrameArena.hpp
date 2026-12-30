// SPDX-License-Identifier: MIT
#pragma once
#include "FecsExchange.hpp"

namespace orchard::pascal::frame {
namespace acr { class Space; }

// Owner-sampled device words, never taken from an application. Reading this
// register would need a separate qualified BAR0 session; none is installed.
struct Sample {
    uint64_t generation, ordinal;
    uint32_t boot0, sizeWord; // GP106 BOOT0, PFB 0x100ce0
};
struct Capacity {
    uint64_t nominal, addressable;
    gr::Reservation interior; // bounds only; NOT a statement of free memory
};
bool capacity(Sample first, Sample second, Capacity &out);

// One exclusive, contiguous allocation from a future physical VRAM owner.
// It must exclude every live, protected and firmware-owned allocation.
// Numeric validation is not a substitute for pinning it.
struct Grant {
    uint64_t generation, ticket;
    gr::Reservation extent;
    unsigned channels, channel, group, runQueue;
};
struct Placement {
    firmware::BankPlacement banks;
    gr::fecs::Storage storage;
    gr::Reservation runlist, workspace, temporary;
    uint64_t userd;
};

// Two phases: secure banks precede the firmware query for the context
// size. Only after that query can the rest of the grant be subdivided.
class Arena final {
public:
    Arena() = default;
    Arena(const Arena &) = delete;
    Arena &operator=(const Arena &) = delete;
    bool begin(Sample, Sample, Grant, firmware::BankPlacement &);
    bool place(Grant, const gr::Routing &, gr::fecs::Sizes, Placement &);
    // Only during initial context creation, before a saved template exists.
    bool initial(Grant, const gr::Input &, gr::fecs::Binding, Placement &, gr::Workspace &) const;
#ifdef ORCHARD_INSTANCE_WINDOW
    // The FECS byte count, not the page-rounded reservation size.
    size_t initialBytes(Grant g) const { return phase_==Phase::placed && same(g) ? context_ : 0; }
#endif
    bool contains(Grant, const gr::Input &) const;
    bool runlist(Grant, const gr::Input &, gr::Reservation &) const;
    void invalidate();
private:
    friend class acr::Space;
    // ACR retains its host pages across the channel lifetime. The
    // original standalone graphics tests do not have that reservation.
    bool pinned_=false;
    channel::Mappings maps_{};
    enum class Phase { empty, bank, placed, closed };
    bool same(Grant) const;
    bool matches(Grant, const gr::Input &) const;
    Phase phase_=Phase::empty;
    Grant grant_{};
    uint64_t measured_=0;
    Placement plan_{};
    gr::Sample first_{},second_{};
    unsigned context_=0;
};
}
