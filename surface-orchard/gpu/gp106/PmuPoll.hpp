// SPDX-License-Identifier: MIT
#pragma once
#include "PmuIsolation.hpp"
#include "PmuPort.hpp"
#ifdef ORCHARD_PMU_ROUTES
#include "PostRoutes.hpp"
#endif
#if !defined(ORCHARD_PMU_POLL) || defined(ORCHARD_PMU_HOST)
#error "Polling and message interrupts are distinct, non-boot builds"
#endif
#ifdef KERNEL
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/pci/IOPCIFamilyDefinitions.h>
#endif

namespace orchard::pascal::pmu {
#ifdef KERNEL
static_assert(Isolation::command==(kIOPCICommandInterruptDisable|kIOPCICommandMemorySpace) &&
              !(Isolation::command&kIOPCICommandBusLead));
#endif

// The controller must own all config changes, keep delivery disabled,
// and retain the board, ROM, gate, loop and mapper through retirement.
// No IOInterruptEventSource is created, borrowed or enabled here.
template<class Bus>
class Poll final : private Authority {
#ifdef ORCHARD_PMU_DECODE
    template<class> friend class Decode;
    CommandBudget budget{};
    bool seeded=false;
    size_t enclosingBytes=0;
    const IOLock *commandLock=nullptr;
#ifdef ORCHARD_PMU_POST
    uint32_t posted=0;
    const DomainLease<IOMapper> *domain=nullptr;
    uint64_t service=0,endpointId=0;
#ifdef ORCHARD_PMU_ROUTES
    PostRoutes discovery;
#endif
#ifdef ORCHARD_COLD_COPY
    const ColdTicket *handoff=nullptr;
    const frame::Survey *report=nullptr;
    bool separateOutputs(uintptr_t address,size_t n) const {
        auto apart=[&](const void *value,size_t bytes) {
            const auto p=reinterpret_cast<uintptr_t>(value);
            return !p || (address<p ? p-address>=n : address-p>=bytes);
        };
        return apart(handoff,sizeof(*handoff)) && apart(report,sizeof(*report));
    }
#endif
#endif
#endif
    enum State : unsigned { fresh, checking, active, closed };
    frame::Device d;
    const frame::Lease lease;
    const Approval image;
    Controls routes;
    IOWorkLoop &loop;
    IOSimpleLock &gate;
    Isolation pci{};
    unsigned phase=fresh;
#ifdef ORCHARD_NESTED_POLL
    uint8_t powerOffset=0;
    uint32_t powerHeader=0;
    bool confirmPower(unsigned state) {
        UInt8 position=0;
        uint32_t word=0;
        if (!live(state) || !d.pci.findPCICapability(kIOPCIPowerManagementCapability,&position) ||
            !live(state) || !pci.powerHeader(position,word) ||
            (state==active && (position!=powerOffset || word!=powerHeader)) ||
            d.pci.configRead32(position)!=word || !live(state) ||
            (d.pci.configRead16(uint8_t(position+4))&0x8003) || !live(state)) return false;
        powerOffset=position;
        powerHeader=word;
        return true;
    }
#endif

    bool live(unsigned state=active) const {
#ifdef ORCHARD_PMU_ROUTES
        if (!discovery.current()) return false;
#endif
#ifdef ORCHARD_COLD_COPY
        if (handoff && !handoff->active()) return false;
#endif
#ifdef ORCHARD_PMU_POST
        if (domain && !domain->live()) return false;
#endif
        return __atomic_load_n(&phase,__ATOMIC_ACQUIRE)==state &&
               __atomic_load_n(&d.epoch,__ATOMIC_ACQUIRE)==lease.generation;
    }
    bool owns() const {
#ifdef ORCHARD_PMU_ROUTES
        if (!discovery.current()) return false;
#endif
#ifdef ORCHARD_COLD_COPY
        if (handoff && !handoff->active()) return false;
#endif
#ifdef ORCHARD_PMU_POST
        if (domain && (!domain->same(d.mapper) || !service || !endpointId || service==endpointId ||
            d.owner.getRegistryEntryID()!=service || d.pci.getRegistryEntryID()!=endpointId)) return false;
#endif
        return !d.owner.isInactive() && !d.pci.isInactive() && d.owner.getProvider()==&d.pci &&
               d.pci.isOpen(&d.owner) && d.owner.getWorkLoop()==&loop &&
               !loop.onThread() && !loop.inGate();
    }
    bool begin() {
#ifdef ORCHARD_NESTED_POLL
        if (!image.stoppedDevinitOnly || image.preos) return false;
#endif
#ifdef ORCHARD_PMU_DECODE
        if (seeded && !budget.check()) return false;
#endif
        const auto known=[](Clock c) { return c==Clock::production || c==Clock::leave; };
        if (!lease.valid() || lease.command!=Isolation::command || !image.ticket ||
            image.generation!=lease.generation || !image.image.p || image.image.size!=0x90000 ||
            routes.generation!=lease.generation || routes.stall || routes.nonstall ||
            !known(routes.subsystem) || !known(routes.block) || !live(checking) || !owns()) return false;
        if (!endpoint(d.pci.configRead32(kIOPCIConfigVendorID),
                      d.pci.configRead32(kIOPCIConfigSubSystemVendorID),
                      d.pci.configRead32(kIOPCIConfigRevisionID),d.pci.getBusNumber(),
                      d.pci.getDeviceNumber(),d.pci.getFunctionNumber()) ||
            !live(checking)) return false;
#ifdef ORCHARD_PMU_DECODE
        if (seeded) {
#ifdef ORCHARD_NESTED_DECODE
            if (!commandLock || !powerOffset || !powerHeader ||
                d.pci.configRead16(kIOPCIConfigCommand)!=Isolation::command || !live(checking)) return false;
#endif
            if (!pci.matches(d.pci,true)) return false;
        } else
#endif
        if (!pci.capture(d.pci)) return false;
        if (!live(checking)) return false;
#ifdef ORCHARD_NESTED_POLL
        return confirmPower(checking) && owns();
#else
        const auto config=pciState(&d.pci);
        return config.card && !config.power && config.command==lease.command && live(checking) && owns();
#endif
    }
    bool approval(Approval &a) override {
        if (!live()) return false;
        a=image;
        return true;
    }
    bool intact(const Approval &a) override {
        return live() && a.generation==image.generation && a.ticket==image.ticket &&
#ifdef ORCHARD_NESTED_POLL
               a.stoppedDevinitOnly && image.stoppedDevinitOnly &&
#endif
               a.image.p==image.image.p && a.image.size==image.image.size &&
               a.version==image.version && a.hwcfg==image.hwcfg && a.preos==image.preos;
    }
    bool separate(const volatile void *p,size_t n) override {
        const auto address=reinterpret_cast<uintptr_t>(p);
        const auto start=reinterpret_cast<uintptr_t>(this);
        const auto ownerGate=reinterpret_cast<uintptr_t>(&gate);
#ifdef ORCHARD_PMU_ROUTES
        if (!discovery.separate(address,n)) return false;
#endif
#ifdef ORCHARD_COLD_COPY
        if (!separateOutputs(address,n)) return false;
#ifdef ORCHARD_COLD_JOB
        if (handoff && !handoff->separate(p,n)) return false;
#endif
#endif
#ifdef ORCHARD_PMU_POST
        if (domain) {
            const auto held=reinterpret_cast<uintptr_t>(domain);
            if (address<held ? held-address<n : address-held<sizeof(*domain)) return false;
        }
#endif
#ifdef ORCHARD_PMU_DECODE
        const auto serial=reinterpret_cast<uintptr_t>(commandLock);
        if (seeded && (!serial || (serial>=address && serial-address<n) ||
                       (start<address && address-start<enclosingBytes))) return false;
#endif
        return live() && address && n==4096 && address<=UINTPTR_MAX-n &&
               (start<address ? address-start>=sizeof(*this) : start-address>=n) &&
               (ownerGate<address || ownerGate-address>=n);
    }
    Controls *lock(const Approval &a) override {
        // PCI queries may sleep. The owner must revoke under the gate
        // before changing config and drain outside the gate before teardown.
        if (!intact(a) || !owns() || !pci.matches(d.pci,false)) return nullptr;
        IOSimpleLockLock(&gate);
        if (intact(a)) return &routes;
        IOSimpleLockUnlock(&gate);
        return nullptr;
    }
    void unlock(Controls *) override { IOSimpleLockUnlock(&gate); }
    bool pause(unsigned us) override {
        if (!live() || (us!=1 && us!=10 && us!=100)) return false;
        IODelay(us);
        return live();
    }
public:
    Poll(frame::Device device,frame::Lease grant,Approval candidate,Controls initial,
         IOWorkLoop &work,IOSimpleLock &lock)
        :d(device),lease(grant),image(candidate),routes(initial),loop(work),gate(lock) {}
    Poll(const Poll &)=delete;
    Poll &operator=(const Poll &)=delete;

    void revokeLocked() { __atomic_store_n(&phase,closed,__ATOMIC_RELEASE); }
    void revoke() {
        IOSimpleLockLock(&gate);
        revokeLocked();
        IOSimpleLockUnlock(&gate);
    }
    [[nodiscard]] Receipt run() {
        unsigned before=fresh;
        const Receipt refused{Progress::refused,vbios::devinit::Result::stale};
        if (!__atomic_compare_exchange_n(&phase,&before,checking,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))
            return refused;
        const bool ready=begin();
        IOSimpleLockLock(&gate);
        const bool granted=ready && live(checking);
        __atomic_store_n(&phase,granted ? active : closed,__ATOMIC_RELEASE);
        IOSimpleLockUnlock(&gate);
#ifdef ORCHARD_NESTED_DECODE
        // The enclosing owner already changed PCI command twice. Do not
        // park against a different endpoint after a failed handoff.
        if (seeded && !granted)
            return {Progress::isolated,vbios::devinit::Result::badReceipt};
#endif
        if (!granted) return refused;

        Port<Bus> port(d,lease,*this);
#ifdef ORCHARD_NESTED_POLL
        port.powerOffset=powerOffset;
        port.powerHeader=powerHeader;
#endif
#ifdef ORCHARD_PMU_DECODE
        if (seeded) port.outer=&budget;
#endif
        const auto result=port.run();
        const bool complete=result.state==Progress::completed && live() && owns() &&
#ifdef ORCHARD_NESTED_POLL
                            confirmPower(active) &&
#endif
                            pci.matches(d.pci,true) && !routes.stall && !routes.nonstall;
        IOSimpleLockLock(&gate);
        const bool valid=complete && live();
        revokeLocked();
        IOSimpleLockUnlock(&gate);
        if (!valid && result.state==Progress::completed)
            return {Progress::isolated,vbios::devinit::Result::badReceipt};
#ifdef ORCHARD_PMU_POST
        if (valid) posted=port.initial|2u;
#endif
        return result;
    }
};
}
