// SPDX-License-Identifier: MIT
#pragma once
#if !defined(ORCHARD_PMU_DECODE) || !defined(ORCHARD_PMU_POLL)
#error "Separate, non-boot polling owner only"
#endif
#include "PmuPoll.hpp"

namespace orchard::pascal::pmu {
// Hold an exclusive open and a power lease until run() has drained.
// Revoke from a sleepable thread outside both locks, before changing
// epoch or PCI configuration. Never release a possible writer on error.
template<class Bus>
class Decode final {
    static constexpr uint16_t masked=0x400,enabled=Isolation::command;
    Poll<Bus> work;
    IOLock &commands;
    IODeviceMemory *bar=nullptr;
    uint64_t started=0,last=0;
    bool used=false,retired=false,attempted=false;

    bool candidate() const {
        const auto &a=work.image;
        const auto &r=work.routes;
        const auto valid=[](Clock c) { return c==Clock::leave || c==Clock::production; };
        if (!work.lease.valid() || work.lease.command!=enabled || !a.ticket ||
            a.generation!=work.lease.generation || !a.image.p || a.image.size!=0x90000 ||
            reinterpret_cast<uintptr_t>(a.image.p)>UINTPTR_MAX-a.image.size ||
            !a.version || a.version==UINT32_MAX || r.generation!=a.generation ||
            r.stall || r.nonstall || !valid(r.subsystem) || !valid(r.block)) return false;
        vbios::Layout layout{};
        vbios::devinit::Plan plan{};
        return vbios::inspect(a.image,layout)==vbios::Result::layoutOnly && !layout.primary.offset &&
               layout.version==a.version && bool(layout.preos.code.bytes)==a.preos &&
               vbios::devinit::size(a.image,a.hwcfg,a.preos,plan)==vbios::devinit::Result::fits;
    }
    Config state(uint64_t generation,uint32_t base) {
        auto &d=work.d;
#include "BarState.inc"
    }
    bool live() const {
        return !retired && __atomic_load_n(&work.d.epoch,__ATOMIC_ACQUIRE)==work.lease.generation;
    }
    bool timed() {
        uint64_t ticks=0,ns=0;
        clock_get_uptime(&ticks);
        absolutetime_to_nanoseconds(ticks,&ns);
        if (!ns || ns<last) return false;
        last=ns;
        if (!started) started=ns;
        return ns-started<8000000000ULL;
    }
    bool confirm() {
        if (!live() || !work.owns() || !timed()) return false;
        const auto s=state(work.lease.generation,work.lease.base);
        return s.card && !s.power && s.command==work.pci.expected && live() &&
               work.pci.matches(work.d.pci,true) && work.owns() && timed() && live();
    }
    template<uint16_t before,uint16_t after> bool change() {
        static_assert((before==masked && (after==enabled || !after)) ||
                      (after==masked && (before==enabled || !before)));
        if (work.pci.expected!=before || !confirm()) return false;
        auto &pci=work.d.pci;
        if (pci.configRead16(kIOPCIConfigCommand)!=before || !timed() || !live()) return false;
        // The high half of the dword is PCI Status. Never echo it back.
        attempted=true;
        pci.configWrite16(kIOPCIConfigCommand,after);
        work.pci.expected=after;
        return confirm();
    }
    bool acquire() {
        if (!live() || !work.owns() || !timed()) return false;
        auto &p=work.d.pci;
        if (!endpoint(p.configRead32(kIOPCIConfigVendorID),p.configRead32(kIOPCIConfigSubSystemVendorID),
                      p.configRead32(kIOPCIConfigRevisionID),p.getBusNumber(),p.getDeviceNumber(),
                      p.getFunctionNumber()) || !live()) return false;
        work.pci.expected=0;
        if (!work.pci.capture(p) || !change<0,masked>() || !change<masked,enabled>()) return false;
        // Keep the same capability snapshot during the entire poll.
        work.seeded=true;
        work.enclosingBytes=sizeof(*this);
        work.commandLock=&commands;
        return true;
    }
public:
    Decode(frame::Device device,frame::Lease target,Approval a,Controls c,
           IOWorkLoop &loop,IOSimpleLock &gate,IOLock &config)
        :work(device,target,a,c,loop,gate),commands(config) {}
    Decode(const Decode &)=delete;
    Decode &operator=(const Decode &)=delete;
    void revoke() {
        IOLockLock(&commands);
        retired=true;
        work.revoke();
        IOLockUnlock(&commands);
    }
    [[nodiscard]] Receipt run() {
        const Receipt refused{Progress::refused,vbios::devinit::Result::stale};
        const Receipt uncertain{Progress::isolated,vbios::devinit::Result::badReceipt};
        if (__atomic_exchange_n(&used,true,__ATOMIC_ACQ_REL) || !candidate()) return refused;
        IOLockLock(&commands);
        const bool ready=acquire();
        IOLockUnlock(&commands);
        if (!ready) return attempted ? uncertain : refused;

        // No command lock around ROM comparison, delays or PPWR stores.
        // Retirement can win during any of those operations.
        const auto result=work.run();
        if (result.state==Progress::isolated) return result;
        IOLockLock(&commands);
        const bool parked=change<enabled,masked>() && change<masked,0>();
        IOLockUnlock(&commands);
        return parked ? result : uncertain;
    }
};
}
