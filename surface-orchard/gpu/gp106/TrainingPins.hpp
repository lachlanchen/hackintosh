// SPDX-License-Identifier: MIT
#pragma once
#if !defined(ORCHARD_UPLOAD_PORT) || !defined(ORCHARD_UPLOAD_SYNC)
#error "The scheduler handoff requires the isolated synchronized uploader"
#endif
#include "FifoPage.hpp"
#include "FifoRegisters.hpp"
#include "Pramin.hpp"

namespace orchard::pascal::channel {
// Retain the uploader's actual CPU mappings through USERD and FIFO setup.
// Matching BAR offsets alone do not identify the same live mappings.
// The exclusive owner must still pin their physical backing until retirement.
struct TrainingPins {
    FifoPage selector, global, slot;
    volatile uint32_t *aperture;
    uint64_t userd, list, generation, ticket;
    uint32_t channel,route;
    uint32_t entry[4];

    bool sane() const {
        const auto p=reinterpret_cast<uintptr_t>(aperture);
        auto outside=[&](FifoPage v) {
            const auto n=reinterpret_cast<uintptr_t>(v.words);
            return n<p || n>=p+pramin::span;
        };
        return p && !(p%page) && p<=UINTPTR_MAX-pramin::span &&
            ticket && generation && channel<fifo::channels && route<fifo::lists &&
            selector.exact(pramin::selector&~(page-1)) && global.exact(fifo::global) &&
            slot.exact(fifo::slotPage(channel)) && selector.words!=slot.words &&
            selector.words!=global.words && global.words!=slot.words &&
            outside(selector) && outside(global) && outside(slot) &&
            userd && userd<vaLimit && !(userd%userdBytes) && list && list<vaLimit &&
            !(list%page) && userd/page!=list/page && pramin::window(userd) &&
            pramin::window(userd)==pramin::window(list);
    }
    volatile uint32_t *at(uint64_t vram) const {
        return aperture+((vram&(pramin::span-page))/4);
    }
};
}
