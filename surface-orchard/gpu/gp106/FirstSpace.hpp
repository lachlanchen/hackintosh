// SPDX-License-Identifier: MIT
#pragma once
#include "FrameArena.hpp"

namespace orchard::pascal::frame::initial {
// Host mirror, not a DMA object. Stage the instance and only the reserved
// table prefix separately. No RAMFC, submission queue or host mappings.
constexpr unsigned capacity=6+9+16;
struct Mirror {
    uint8_t instance[page];
    uint8_t tables[capacity*page];
};
struct Input {
    const Arena &arena;
    Grant grant;
    const gr::Input &channel;
    gr::fecs::Binding binding;
};

bool encode(const Input &, Mirror &);
bool inspect(const Input &, const Mirror &);
}
