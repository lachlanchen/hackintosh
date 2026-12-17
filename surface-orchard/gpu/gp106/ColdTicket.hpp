// SPDX-License-Identifier: MIT
#pragma once
#if !defined(ORCHARD_COLD_COPY) || !defined(ORCHARD_PMU_POST) || !defined(ORCHARD_COPY_CARD) || \
    !defined(ORCHARD_PMU_DECODE) || !defined(ORCHARD_PMU_POLL) || !defined(ORCHARD_PMU_PORT) || \
    !defined(ORCHARD_PMU_SEQUENCE) || !defined(ORCHARD_ROUTE_PROBE) || !defined(ORCHARD_ENGINE_PATHS) || \
    defined(ORCHARD_BOARD_WINDOW) || defined(ORCHARD_PMU_HOST) || defined(ORCHARD_INVENTORY_ONLY) || \
    defined(ORCHARD_CAPACITY_ONLY)
#error "Requires the separate, consistently compiled cold copy target"
#endif
#include "FrameProbe.hpp"
#include "PmuIsolation.hpp"

namespace orchard::pascal {
namespace pmu { template<class> class Decode; }
namespace copy { class HostDispatch; }

// Wired, private storage owned until both workers and any callbacks drain.
// One cold attempt, one consumer. A premature claim burns the ticket
// without reading any field that the producer could still be writing.
class ColdTicket final {
    template<class> friend class pmu::Decode;
    friend class copy::HostDispatch;
public:
    ColdTicket()=default;
    ColdTicket(const ColdTicket &)=delete;
    ColdTicket &operator=(const ColdTicket &)=delete;
private:
    struct Source {
        IOPCIDevice *parent;
        IOService *owner;
        IODeviceMemory *bar;
        const uint64_t *epoch;
        pmu::Isolation isolation;
    };
    enum Phase : unsigned { fresh, filling, sealed, spent };
    unsigned phase=fresh;
    Source source{};
    frame::AfterInit record{};

    bool move(unsigned from,unsigned to) {
        return __atomic_compare_exchange_n(&phase,&from,to,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
    }
    bool reserve() { return move(fresh,filling); }
    void publish(const frame::AfterInit &r,const frame::Device &d,
                 IODeviceMemory &bar,const pmu::Isolation &pci) {
        source={&d.pci,&d.owner,&bar,&d.epoch,pci};
        record=r;
        (void)move(filling,sealed);
    }
    frame::AfterInit take(Source &out) {
        if (__atomic_exchange_n(&phase,spent,__ATOMIC_ACQ_REL)!=sealed) return {};
        out=source;
        return record;
    }
};
}
