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
#include "PowerDrain.hpp"
#ifdef ORCHARD_COLD_JOB
#include "ColdRanges.hpp"
#endif
#ifdef KERNEL
#include <IOKit/IOWorkLoop.h>
#else
struct IOWorkLoop;
#endif

namespace orchard::pascal {
namespace pmu { template<class> class Decode; }
namespace copy { class HostDispatch; }
#ifdef ORCHARD_COLD_JOB
namespace copy { template<class> class ColdJob; }
#endif

// Exclusive PCI ownership is required. A dword read/modify/write would
// echo Status, including errors latched since the previous observation.
namespace copy {
template<uint16_t Before,uint16_t After,class PCI,class Granted,class Accessible>
[[nodiscard]] bool changeCommand(PCI &pci,Granted granted,Accessible accessible) {
    static_assert((Before==2 && (After==0 || After==6)) ||
                  (After==2 && (Before==0 || Before==6)));
    constexpr uint8_t command=4,status=6;
    const auto quiet=[&] { return (pci.configRead16(status)&0xf918)==0x10; };
    // A deferred power change can still allow readback (or the final
    // decode undo), but not a new enable. Recheck after every access.
    if (!accessible() || !quiet() || !accessible() || pci.configRead16(command)!=Before ||
        !accessible() || !granted()) return false;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    pci.configWrite16(command,After);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    return accessible() && pci.configRead16(command)==After && accessible() &&
           quiet() && accessible();
}
}

// Wired, private storage owned until both workers and any callbacks drain,
// including the last Decode::revoke() even after the ticket was consumed.
// One cold attempt, one consumer. A premature claim burns the ticket
// without reading any field that the producer could still be writing.
class ColdTicket final {
    template<class> friend class pmu::Decode;
    friend class copy::HostDispatch;
#ifdef ORCHARD_COLD_JOB
    template<class> friend class copy::ColdJob;
    const ColdRanges *ranges_=nullptr;
#endif
public:
#ifdef ORCHARD_COLD_JOB
    bool separate(const volatile void *p,size_t length) const {
        return !ranges_ || ranges_->separate(p,length);
    }
#endif
    ColdTicket(IOPCIDevice &parent,IOService &owner):parent_(parent),owner_(owner) {}
    ColdTicket(const ColdTicket &)=delete;
    ColdTicket &operator=(const ColdTicket &)=delete;
    // The power owner invalidates custody before giving up its original
    // open. A later open by the very same service cannot restore it.
    // Forward will-change here for the entire job, not to a pointer to
    // whichever worker the service thinks is currently executing. A
    // did-change or detach retires the original grant without taking locks.
    [[nodiscard]] unsigned willChange(const IOService *provider);
    void revoke() {
        __atomic_store_n(&retired,true,__ATOMIC_RELEASE);
        power_.retire();
    }
    bool live() const { return !__atomic_load_n(&retired,__ATOMIC_ACQUIRE); }
    // Programming requires a live power window. The copy side separately
    // permits bounded cleanup during a deferred notification.
    bool active() const { return live() && power_.running(); }
private:
    struct Source {
        const ColdTicket *token;
        IOPCIDevice *parent;
        IOService *owner;
        IOWorkLoop *loop;
        IODeviceMemory *bar;
        const uint64_t *epoch;
        pmu::Isolation isolation;
    };
    enum Phase : unsigned { fresh, filling, sealed, spent
#ifdef ORCHARD_COLD_OPEN
                            , opening
#endif
    };
    IOPCIDevice &parent_;
    IOService &owner_;
    PowerDrain power_;
    unsigned phase=fresh;
    bool retired=false;
    Source source{};
    frame::AfterInit record{};

    bool move(unsigned from,unsigned to) {
        return __atomic_compare_exchange_n(&phase,&from,to,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
    }
    bool reserve(const frame::Device &d) {
#ifdef ORCHARD_COLD_OPEN
        // Keep the pre-open power interval. A notification cannot be
        // forgotten by entering a second interval after open().
        if (move(opening,filling))
            return &d.pci==&parent_ && &d.owner==&owner_ && active();
#endif
        return &d.pci==&parent_ && &d.owner==&owner_ && live() &&
               move(fresh,filling) && power_.enter() && active();
    }
    void publish(const frame::AfterInit &r,const frame::Device &d,
                 IOWorkLoop &loop,IODeviceMemory &bar,const pmu::Isolation &pci) {
        source={this,&d.pci,&d.owner,&loop,&bar,&d.epoch,pci};
        record=r;
        (void)move(filling,sealed);
    }
    frame::AfterInit take(Source &out) {
        if (__atomic_exchange_n(&phase,spent,__ATOMIC_ACQ_REL)!=sealed || !active()) return {};
        out=source;
        return record;
    }
};
}
