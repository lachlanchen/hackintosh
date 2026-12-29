// SPDX-License-Identifier: GPL-2.0-only
#include "Personal.h"
#include <string.h>

namespace AirportWCL {
static inline uint16_t read16(const uint8_t *p) {
    return static_cast<uint16_t>(p[0] | (p[1] << 8));
}
}

// Keep the mixed-mode admission rule identical to the driver's. This is
// an advertisement check only; CoreWLAN owns association and credentials.
#include "../radio/personal/StationHotspot.inc"

bool OrchardTransitionIE(const uint8_t *elements, size_t length) {
    if (!elements || length > 0x800) return false;
    bool matched = false;
    for (size_t i = 0; i < length;) {
        if (length - i < 2) return false;
        const unsigned type = elements[i], n = elements[i + 1];
        i += 2;
        if (n > length - i) return false;
        if (type == 48) {
            if (matched || !transitionPersonal(elements + i, n)) return false;
            matched = true;
        } else if (type == 221 && n >= 4 && !memcmp(elements + i, "\x00\x50\xf2\x01", 4)) {
            return false;
        }
        i += n;
    }
    return matched;
}
