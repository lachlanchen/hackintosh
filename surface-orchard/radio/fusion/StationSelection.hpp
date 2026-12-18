// SPDX-License-Identifier: GPL-2.0-only
#pragma once

namespace orchard::fusion {
// 24G720 publishes 0x11 on open, device-mapped PCI endpoints. This
// selection is not authority: the caller also checks the actual holder
// and the gate's retained private mapper before and after qualification.
inline bool stationSelection(bool mapped, bool held, bool absent, bool zero, bool selected) {
    if (held && !mapped) return false;
    if (selected) return held && !absent && !zero;
    return absent ? mapped && !zero : zero;
}
}
