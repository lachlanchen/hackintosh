// SPDX-License-Identifier: MIT
#pragma once
#include "FrameArena.hpp"

namespace orchard::pascal::frame::acr {
// These are device IOVAs, not CPU pointers or framebuffer addresses.
// A single owner must pin the mapper, both image mappings and the grant
// until a separate confirmed firmware unload or board quiescence.
struct Backing {
    uint64_t generation, ticket, domain;
    uint64_t load[5], unload;
};
struct Layout {
    firmware::BankPlacement banks;
    firmware::BootstrapMapping images;
    gr::Reservation instance, tables;
};
struct Mirror {
    uint8_t instance[page], tables[5*page];
};
static_assert(sizeof(Mirror)==6*page && sizeof(firmware::Bootstrap::loadPages)==5*page &&
              sizeof(firmware::Bootstrap::unloadPages)==page);

// One dedicated address space, not the graphics channel. No bus access
// or firmware loading. A transport is accepted only after independently
// authenticated startup with the original region and backing owner.
class Space final {
public:
    explicit Space(firmware::sec2boot::QueuePort &port) : transport_(port) {}
    Space(const Space &)=delete;
    Space &operator=(const Space &)=delete;
    [[nodiscard]] bool prepare(Sample, Sample, Grant, const Backing &, Layout &, Mirror &);
    [[nodiscard]] bool inspect(const Backing &, const Mirror &) const;
    [[nodiscard]] bool confirm(const Backing &, const Mirror &, const Backing &, const Mirror &);
    [[nodiscard]] bool start(const Backing &, const firmware::sec2boot::Lease &);
    [[nodiscard]] bool step(const Backing &);
    bool complete() const;
    [[nodiscard]] gr::fecs::Session *handoff(const Backing &, uint32_t cleared);
    [[nodiscard]] bool place(const Backing &, const gr::Routing &,
                             const channel::Mappings &, Grant &, Placement &);
    const Arena *channelArena() const {
#ifdef ORCHARD_QUEUE_WINDOW
        if (phase_==Phase::training) return &arena_;
#endif
        return phase_==Phase::placed ? &arena_ : nullptr;
    }
    void cancel();
private:
    friend class BootstrapEngine;
    template<class> friend class ControllerWindow;
    template<class> friend class GraphicsWindow;
    template<class> friend class QueueWindow;
    enum class Phase { idle, prepared, confirmed, started, handed, placed, failed, binding, capturing, training };
    Phase phase_=Phase::idle;
    Arena arena_;
    Grant grant_{};
    Backing pages_{};
    Layout layout_{};
    uintptr_t staging_=0;
    firmware::sec2boot::QueueTransport transport_;
    gr::fecs::Session session_;
    bool same(const Backing &) const;
    bool fail();
};
}
