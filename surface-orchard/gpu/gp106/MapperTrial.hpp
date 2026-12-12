#pragma once
#include "Aperture.hpp"

namespace orchard {
// One full attempt per instance, including a failed map or unconfirmed cleanup.
class MemoryRequest {
    bool taken=false;
public:
    bool claim() { return !__atomic_exchange_n(&taken,true,__ATOMIC_ACQ_REL); }
};

inline bool dmaIdle(Config c) {
    return c.card && c.power == 0 && !(c.command & ~0x0400u);
}

// The adapter owns the session, mapper and unpublished training backing.
// A clean result requires the original PCI state after releasing all three.
template <class Device> const char *qualifyMemory(Device &d) {
    if (!d.identified()) return "identity-not-confirmed";
    Config start = d.sample();
    if (!dmaIdle(start)) return "device-not-quiescent";
    if (!d.open()) return "provider-busy";
    const char *result = "state-changed-on-open";
    if (same(start,d.sample())) {
        if (!d.selectMapper()) result="no-device-specific-mapper";
        else if (!same(start,d.sample())) result="state-changed-before-map";
        else {
            result=d.exercise();
            if (!same(start,d.sample())) result="state-changed-during-map";
        }
    }
    d.close();
    return same(start,d.sample()) ? result : "final-state-not-confirmed";
}
}
