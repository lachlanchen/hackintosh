// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>
#ifdef KERNEL
#include "PowerDrain.hpp"
#include <kern/clock.h>
#endif

namespace orchard {
// Read-only BAR probes still have to change PCI memory decoding. Never
// echo the adjacent Status register, or derive a write from unexpected
// command bits. A missing readback is not evidence of a rejected store.
enum class WordChange { denied, uncertain, confirmed };

#ifdef KERNEL
inline bool commandWindow(const PowerDrain &power,bool enable) {
    return enable ? power.running() : power.restoring([] {
        uint64_t ticks=0,ns=0;
        clock_get_uptime(&ticks);
        absolutetime_to_nanoseconds(ticks,&ns);
        return ns;
    });
}
#endif

template<class PCI,class Permit>
[[nodiscard]] WordChange decodeWord(PCI &pci,uint16_t idle,bool enable,Permit permitted) {
    constexpr uint8_t command=4,status=6;
    const uint16_t mapped=uint16_t(idle|2);
    const auto before=enable ? idle : mapped;
    const auto after=enable ? mapped : idle;
    // Require a capability list and no reported errors or pending INTx.
    // A new error prevents entry. It must not prevent a still-owned undo
    // of our own decode bit, but the result remains unconfirmed.
    constexpr auto quiet=[](uint16_t word) { return (word&0xf918)==0x10; };
    if ((idle&~0x400u) || !permitted()) return WordChange::denied;
    const auto first=pci.configRead16(status);
    if (first==0xffff || !(first&0x10) || (enable && !quiet(first)) ||
        !permitted() || pci.configRead16(command)!=before || !permitted()) return WordChange::denied;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    pci.configWrite16(command,after);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    return permitted() && pci.configRead16(command)==after && permitted() &&
           quiet(pci.configRead16(status)) && quiet(first) && permitted()
        ? WordChange::confirmed : WordChange::uncertain;
}
}
