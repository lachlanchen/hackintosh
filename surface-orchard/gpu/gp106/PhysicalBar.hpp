// SPDX-License-Identifier: MIT
#pragma once

namespace orchard {
// A PCI BAR is in the CPU physical address space, never a DMA address.
// The adapter supplies IOKit or the host fixture, including the map flags.
template<class Bus> const char *barPage(Bus &bus) {
    constexpr unsigned extent=16u<<20, bytes=4096;
    auto *bar=bus.descriptor();
    if (!bar) return "no-descriptor";
    const auto raw=bus.registerValue();
    if (!raw || (raw & (extent-1))) return "register";
    if (bar->getLength()!=extent) return "descriptor-length";
    if (!bus.matches(bar,raw,extent)) return "descriptor-physical";
    auto *map=bus.firstPage(bar);
    if (!map) return "map-failed";
    if (!bus.readOnly(map)) return "map-protection";
    const auto address=map->getVirtualAddress();
    if (!address || (address&(bytes-1)) || map->getLength()!=bytes) return "map-range";
    if (!bus.matches(map,raw,bytes)) return "map-physical";
    if (bar!=bus.descriptor() || raw!=bus.registerValue() || bar->getLength()!=extent ||
        !bus.matches(bar,raw,extent) || !bus.owned()) return "owner-changed";
    return nullptr;
}
}
