// SPDX-License-Identifier: MIT
#pragma once
#include "TrainingLayout.hpp"

namespace orchard::pascal::channel {
// One uncached BAR0 mapping pinned by the exclusive board owner. This
// checks only the CPU view, not its physical origin or mapping lifetime.
struct FifoPage {
    volatile uint32_t *words;
    uint64_t barOffset, length;

    bool exact(uint64_t offset) const {
        const auto start=reinterpret_cast<uintptr_t>(words);
        return start && !(start%page) && start<=~uintptr_t(0)-page &&
               length==page && barOffset==offset;
    }
};
}
