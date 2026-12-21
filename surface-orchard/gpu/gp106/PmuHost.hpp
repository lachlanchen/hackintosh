// SPDX-License-Identifier: MIT
#pragma once
#include "PmuPort.hpp"
#if !defined(ORCHARD_PMU_HOST)
#error "The PPWR host is a separate object, never a qualification request"
#endif
#ifdef KERNEL
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOInterruptEventSource.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/pci/IOPCIFamilyDefinitions.h>
#endif

namespace orchard::pascal::pmu {
static_assert(kIOInterruptTypeEdge==0 && kIOInterruptTypePCIMessaged==0x10000 &&
              kIOInterruptTypePCIMessagedX==0x20000);
// An existing board controller lends all objects, mappings and the frozen
// image until run() returns. Its *secondary* IRQ action owns the same lock
// and restore words. The primary handler never acquires this lock. Keep
// the event source enabled and its binding fixed until the worker drains.
struct Interrupts {
    IOInterruptEventSource &source;
    IOWorkLoop &loop;
    IOSimpleLock &gate;
    Controls &restore;
    IOEventSource::Action action;
    int index;
    IOMemoryMap &master,&power;
};

enum class Dispatch : uint8_t { other, workerHalt, isolate };

template<class Bus>
class Host final : private Authority {
    enum State : unsigned { idle, checking, active, transferred, stopped };
    frame::Device d;
    const frame::Lease lease;
    const Approval approved;
    const Interrupts irq;
    Controls initial{};
    uintptr_t mappings[2]{};
    unsigned phase=idle;
    bool interruptFault=false; // irq.gate, independent of whether the worker wrote anything

    bool live() const {
        return __atomic_load_n(&d.epoch,__ATOMIC_ACQUIRE)==lease.generation &&
               __atomic_load_n(&phase,__ATOMIC_ACQUIRE)==active;
    }
    bool identified(const Approval &a) const {
        return a.ticket==approved.ticket && a.generation==approved.generation &&
               a.version==approved.version && a.preos==approved.preos && a.hwcfg==approved.hwcfg &&
               a.image.p==approved.image.p && a.image.size==approved.image.size;
    }
    bool coherentLocked() const {
        const auto &s=irq.restore;
        return live() && s.generation==initial.generation && (s.stall&~pmuUnit)==initial.stall &&
               s.nonstall==initial.nonstall && s.subsystem==initial.subsystem && s.block==initial.block;
    }
    bool registered() const {
        return irq.source.getProvider()==&d.pci && irq.source.getIntIndex()==irq.index &&
               irq.source.getAction()==irq.action && irq.source.getWorkLoop()==&irq.loop &&
               !irq.source.getAutoDisable() && irq.source.isEnabled() &&
               !irq.loop.inGate() && !irq.loop.onThread();
    }
    static bool apart(uintptr_t first,size_t size,uintptr_t second,size_t amount) {
        return first && second && size && amount &&
            first<=UINTPTR_MAX-size && second<=UINTPTR_MAX-amount &&
            (first<second ? second-first>=size : first-second>=amount);
    }
    bool pageAt(IOMemoryMap &map,unsigned offset,uintptr_t &addr) const {
        IOByteCount length=0;
        addr=map.getVirtualAddress();
        return addr && !(addr%4096) && addr<=UINTPTR_MAX-4096 &&
               map.getAddressTask()==kernel_task && map.getLength()==4096 &&
               (map.getMapOptions()&(kIOMapCacheMask|kIOMapReadOnly))==kIOMapInhibitCache &&
               map.getPhysicalSegment(0,&length,kIOMemoryMapperNone)==lease.base+offset &&
               length==4096 && apart(addr,4096,reinterpret_cast<uintptr_t>(this),sizeof(*this)) &&
               apart(addr,4096,reinterpret_cast<uintptr_t>(&irq.restore),sizeof(Controls)) &&
               apart(addr,4096,reinterpret_cast<uintptr_t>(approved.image.p),approved.image.size);
    }
    bool wired() {
        int type=0;
        return lease.valid() && approved.generation==lease.generation && approved.ticket &&
            approved.image.p && approved.image.size==0x90000 && irq.index>=0 && irq.action &&
            registered() && !d.pci.isInactive() && !d.owner.isInactive() &&
            d.owner.getProvider()==&d.pci && d.pci.isOpen(&d.owner) &&
            d.pci.getInterruptType(irq.index,&type)==kIOReturnSuccess &&
            // Apple reports both message flags for MSI-X. Only MSI here.
            type==(kIOInterruptTypePCIMessaged|kIOInterruptTypeEdge) &&
            pageAt(irq.master,0,mappings[0]) && pageAt(irq.power,page,mappings[1]) &&
            mappings[0]!=mappings[1] && registered();
    }

    bool approval(Approval &a) override {
        if (__atomic_load_n(&phase,__ATOMIC_ACQUIRE)!=checking || !wired()) return false;
        IOSimpleLockLock(&irq.gate);
        initial=irq.restore;
        const auto known=[](Clock c) { return c==Clock::leave || c==Clock::production; };
        bool ok=__atomic_load_n(&phase,__ATOMIC_ACQUIRE)==checking &&
            __atomic_load_n(&d.epoch,__ATOMIC_ACQUIRE)==lease.generation &&
            known(initial.subsystem) && known(initial.block) &&
            detail::readable(initial.stall) && detail::readable(initial.nonstall) &&
            initial.generation==lease.generation && !((initial.stall|initial.nonstall)&pmuUnit);
        if (ok) {
            a=approved;
            __atomic_store_n(&phase,active,__ATOMIC_RELEASE);
        }
        IOSimpleLockUnlock(&irq.gate);
        return ok;
    }
    bool intact(const Approval &a) override {
        return live() && identified(a) && registered() && live();
    }
    bool separate(const volatile void *p,size_t n) override {
        const auto addr=reinterpret_cast<uintptr_t>(p);
        return live() && n==4096 && apart(addr,n,mappings[0],4096) &&
               apart(addr,n,mappings[1],4096) &&
               apart(addr,n,reinterpret_cast<uintptr_t>(this),sizeof(*this)) &&
               apart(addr,n,reinterpret_cast<uintptr_t>(&irq.restore),sizeof(Controls));
    }
    Controls *lock(const Approval &a) override {
        IOSimpleLockLock(&irq.gate);
        // The port has no previous snapshot on its first acquisition.
        // From approval onwards only the stall route may change.
        if (coherentLocked() && identified(a)) return &irq.restore;
        IOSimpleLockUnlock(&irq.gate);
        return nullptr;
    }
    void unlock(Controls *) override { IOSimpleLockUnlock(&irq.gate); }
    bool pause(unsigned us) override {
        if (!live() || (us!=1 && us!=10 && us!=100)) return false;
        IODelay(us);
        return live();
    }
public:
    Host(frame::Device device,frame::Lease grant,Approval image,Interrupts lines)
        :d(device),lease(grant),approved(image),irq(lines) {}
    Host(const Host &)=delete;
    Host &operator=(const Host &)=delete;

    // Before changing the source, clock policy, mappings or power, revoke
    // under the shared lock. Drain the worker separately outside the gate.
    void revokeLocked() {
        __atomic_store_n(&phase,stopped,__ATOMIC_RELEASE);
    }
    void revoke() {
        IOSimpleLockLock(&irq.gate);
        revokeLocked();
        IOSimpleLockUnlock(&irq.gate);
    }
    // The controller's secondary action holds irq.gate. Service unrelated
    // units separately. Never consume a HALT here: the ROM worker needs
    // both the CPU halt and the TOP marker before it can clear that bit.
    [[nodiscard]] Dispatch interruptLocked(IOInterruptEventSource &source,int count) {
        const auto state=__atomic_load_n(&phase,__ATOMIC_ACQUIRE);
        if (state==stopped) return Dispatch::isolate;
        if (state!=active) return Dispatch::other;
        auto isolate=[&] {
            interruptFault=true;
            revokeLocked();
            return Dispatch::isolate;
        };
        const auto &s=irq.restore;
        if (&source!=&irq.source || count<=0 || !coherentLocked()) return isolate();

        auto word=[&](unsigned slot,unsigned index) {
            if (!live()) return UINT32_MAX;
            return PhysicalWords::read(reinterpret_cast<volatile uint32_t *>(mappings[slot])+index/4);
        };
        const auto pending=word(0,0x100);
        const auto nonstall=word(0,0x104);
        if (!detail::readable(pending) || !detail::readable(nonstall) || (nonstall&pmuUnit) || !live())
            return isolate();
        if (!(pending&pmuUnit)) return Dispatch::other;
        if (!(s.stall&pmuUnit) || word(0,0)!=0x136000a1 ||
            word(0,0x140)!=s.stall || word(0,0x144)!=s.nonstall) return isolate();

        auto power=[&](Input key) { return word(1,uint32_t(key)-page); };
        const auto status=power(Input::irq);
        const auto control=power(Input::control);
        if (!detail::readable(status) || !(status&delivery::halt) || (status&delivery::unexpected) ||
            !detail::readable(control) || !(control&delivery::halt) ||
            power(Input::mask)!=delivery::enabled ||
            power(Input::destination)!=delivery::destination ||
            (power(Input::externalStatus)&delivery::externalValid) ||
            power(Input::irq)!=status || !live()) return isolate();
        return Dispatch::workerHalt;
    }
    [[nodiscard]] Receipt run() {
        unsigned before=idle;
        if (!__atomic_compare_exchange_n(&phase,&before,checking,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))
            return {Progress::refused,vbios::devinit::Result::stale};
        Port<Bus> port(d,lease,*this);
        auto result=port.run();
        const bool complete=result.state==Progress::completed && intact(approved);
        IOSimpleLockLock(&irq.gate);
        const bool fault=interruptFault;
        const bool ok=complete && coherentLocked() && (irq.restore.stall&pmuUnit);
        __atomic_store_n(&phase,ok ? transferred : stopped,__ATOMIC_RELEASE);
        IOSimpleLockUnlock(&irq.gate);
        if ((result.state==Progress::completed && !ok) ||
            (result.state==Progress::refused && fault))
            return {Progress::isolated,vbios::devinit::Result::badReceipt};
        return result;
    }
};
}
