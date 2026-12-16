// SPDX-License-Identifier: MIT
#pragma once
#if !defined(ORCHARD_HOST_SURVEY) || defined(ORCHARD_ROUTE_PROBE)
#error "Unpublished mapper check only"
#endif
#include "HostControls.hpp"

namespace orchard::pascal::copy {
// No BAR, channel, FIFO or data from user space. The caller pins the
// endpoint and mapper, and checks power, PCI state and lease on each edge.
class HostSurvey final {
public:
    using Current=bool (*)(void *);
    struct Report {
        const char *stage;
        IOReturn status,cleanup;
        bool released() const { return status==kIOReturnSuccess && cleanup==kIOReturnSuccess; }
    };
    [[nodiscard]] static Report exercise(IOMapper &,Current,void *);
private:
    HostControls controls_;
    Payload data_;
    bool direct(IOMapper &) const;
    IOReturn validate(IOMapper &,Current,void *,const char *&);
};
}
