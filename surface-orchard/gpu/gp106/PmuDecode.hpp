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
#ifdef ORCHARD_COLD_COPY
    // Only the winner of reserve() can bind or revoke this ticket.
    // Access under commands; work.handoff is also used during preflight.
    ColdTicket *bound=nullptr;
#endif
    bool used=false,retired=false,attempted=false;
#ifdef ORCHARD_COLD_OPEN
    bool capturedBeforeOpen=false;
    bool captureClosed(Isolation &snapshot,IODeviceMemory &aperture) {
        if (used || bar || capturedBeforeOpen || !live()) return false;
        work.pci.expected=0;
        if (!work.pci.capture(work.d.pci) || !live()) return false;
        snapshot=work.pci;
        bar=&aperture;
        capturedBeforeOpen=true;
        return true;
    }
#endif
#if defined(ORCHARD_COLD_JOB) && (!defined(ORCHARD_NESTED_DECODE) || defined(ORCHARD_NESTED_COPY))
    template<class> friend class orchard::pascal::copy::ColdJob;
    // The worker has returned. An initial refusal is not evidence
    // that this open can be returned to the bus owner.
    bool parked(const ColdTicket &ticket,const IODeviceMemory &expected,Isolation &out) const {
        if (bound!=&ticket || !work.seeded || !attempted || bar!=&expected ||
            work.pci.expected || !ticket.live()) return false;
        out=work.pci;
        return true;
    }
#endif

    bool candidate() const {
#ifdef ORCHARD_PMU_POST
        if (work.d.fence) return false;
#endif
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
               layout.version==a.version &&
#ifdef ORCHARD_NESTED_DECODE
               a.stoppedDevinitOnly && !a.preos && layout.preos.code.bytes &&
#else
               bool(layout.preos.code.bytes)==a.preos &&
#endif
               vbios::devinit::size(a.image,a.hwcfg,a.preos,plan)==vbios::devinit::Result::fits;
    }
#ifdef ORCHARD_NESTED_DECODE
    // Decode edges use the OS capability search as well as the captured
    // header. Only the inner port may poll the fixed position directly.
    Config pollingState() {
        constexpr Config no{false,0xffff,-1};
        auto &p=work.d.pci;
        if (!live() || !work.owns()) return no;
        const auto vendor=p.configRead32(kIOPCIConfigVendorID);
        if (!live() || vendor!=0x1c2010de) return no;
        const auto sub=p.configRead32(kIOPCIConfigSubSystemVendorID);
        if (!live() || sub!=0x00241414) return no;
        const auto revision=p.configRead32(kIOPCIConfigRevisionID);
        if (!live() || !endpoint(vendor,sub,revision,p.getBusNumber(),p.getDeviceNumber(),
                                  p.getFunctionNumber()) || !live()) return no;
        const uint32_t pair=p.configRead32(kIOPCIConfigCommand);
        const auto phase=__atomic_load_n(&work.phase,__ATOMIC_ACQUIRE);
        if (uint16_t(pair)!=work.pci.expected || ((pair>>16)&0xf918)!=0x10 ||
            (phase!=work.fresh && phase!=work.closed) || !live() || !work.confirmPower(phase) ||
            !live() || !work.owns()) return no;
        return {true,uint16_t(pair),0};
    }
#endif
    Config state(uint64_t generation,uint32_t base) {
        auto &d=work.d;
#include "BarState.inc"
    }
    bool live() const {
#ifdef ORCHARD_PMU_ROUTES
        if (!work.discovery.current()) return false;
#endif
#ifdef ORCHARD_COLD_COPY
        if (bound && !bound->active()) return false;
#endif
        return !retired && __atomic_load_n(&work.d.epoch,__ATOMIC_ACQUIRE)==work.lease.generation;
    }
    bool timed() { return work.budget.check(); }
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
#ifdef ORCHARD_COLD_OPEN
        if (!(capturedBeforeOpen ? work.pci.matches(p,true) : work.pci.capture(p))) return false;
#else
        if (!work.pci.capture(p)) return false;
#endif
        if (!change<0,masked>() || !change<masked,enabled>()) return false;
        // Keep the same capability snapshot during the entire poll.
        work.seeded=true;
        work.enclosingBytes=sizeof(*this);
        work.commandLock=&commands;
        return true;
    }
#ifdef ORCHARD_PMU_POST
    // The programming mappings and store authority have already gone.
    // Do not hold either lock across an IOKit map, unmap or the survey.
    struct PostFence final : frame::SurveyFence {
        Decode &owner;
        frame::InventoryProbe probe;
        frame::Survey measured{};
        PostFence(Decode &o,IODeviceMemory &b):SurveyFence(b),owner(o) {}
        uint32_t expectedMarker() const override { return owner.work.posted; }
#ifdef ORCHARD_NESTED_POST
        // Keep the same power capability and disabled message controls
        // across the change from programming to read-only BAR mappings.
        Config sample(IOPCIDevice &device) const override {
            auto &w=owner.work;
            Config state{false,0xffff,-1};
            IOLockLock(&owner.commands);
            if (&device==&w.d.pci && owner.bar==&bar && w.pci.expected==enabled &&
                w.live(w.closed) && owner.live() && owner.timed()) {
                const auto read=owner.pollingState();
                if (read.card && read.command==enabled && !read.power &&
                    w.live(w.closed) && owner.live() && owner.timed()) state=read;
            }
            IOLockUnlock(&owner.commands);
            return state;
        }
#endif
#ifdef ORCHARD_COLD_COPY
        bool allowsSlots(const frame::RouteEvidence &) const override { return false; }
#endif
        bool intact() const override {
            auto &w=owner.work;
            IOLockLock(&owner.commands);
            const bool ok=owner.live() && owner.bar==&bar && owner.timed() && w.owns() &&
                w.pci.expected==enabled && w.pci.matches(w.d.pci,true) &&
                owner.live() && owner.timed();
            IOLockUnlock(&owner.commands);
            return ok;
        }
        bool separate(const volatile void *p,size_t n) const override {
            const auto address=reinterpret_cast<uintptr_t>(p);
            if (!address || n!=4096 || address%4096 || address>UINTPTR_MAX-n) return false;
            auto apart=[&](const void *v,size_t size) {
                const auto other=reinterpret_cast<uintptr_t>(v);
                return other && other<=UINTPTR_MAX-size &&
                       (address<other ? other-address>=n : address-other>=size);
            };
            const auto &image=owner.work.image.image;
#ifdef ORCHARD_PMU_ROUTES
            if (!owner.work.discovery.separate(address,n)) return false;
#endif
#ifdef ORCHARD_COLD_COPY
            if (!owner.work.separateOutputs(address,n)) return false;
#ifdef ORCHARD_COLD_JOB
            if (owner.work.handoff && !owner.work.handoff->separate(p,n)) return false;
#endif
#endif
            return apart(this,sizeof(*this)) && apart(&owner,sizeof(owner)) &&
                   apart(owner.work.domain,sizeof(*owner.work.domain)) &&
                   apart(image.p,image.size) && apart(&owner.commands,1) && apart(&owner.work.gate,1);
        }
        bool observe() {
            auto local=owner.work.d;
            local.fence=this;
            return intact() && probe.take(local,owner.work.lease,measured) &&
                   (measured.state==frame::Observation::Complete ||
                    measured.state==frame::Observation::UnknownTable) &&
#ifdef ORCHARD_NESTED_ROUTES
                   // No FIFO grant: retain the inventory-only sequence,
                   // including its final check, without a second PCI walk.
                   (!owner.work.discovery.fifo_ ||
                    (intact() && owner.work.discovery.observe(local,owner.work.lease,measured))) &&
#elif defined(ORCHARD_PMU_ROUTES)
                   intact() && owner.work.discovery.observe(local,owner.work.lease,measured) &&
#endif
                   intact();
        }
    };
#endif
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
#ifdef ORCHARD_COLD_COPY
        if (bound) bound->revoke();
#endif
        IOLockUnlock(&commands);
    }
#if defined(ORCHARD_COLD_COPY)
    [[nodiscard]] Receipt run(frame::Survey &output,const DomainLease<IOMapper> &domain,
                              ColdTicket *ticket=nullptr) {
#elif defined(ORCHARD_PMU_ROUTES)
    const Candidates *candidates() const { return work.discovery.report(); }
    // A separate idle FIFO lease must outlive the worker and every
    // callback. Never infer it from a POWER or TOP enable bit.
    [[nodiscard]] Receipt run(frame::Survey &output,const DomainLease<IOMapper> &domain,
                              const uint64_t *fifoReady=nullptr) {
#elif defined(ORCHARD_PMU_POST)
    // Caller provides exclusive kernel storage. A survey is historical
    // evidence, never authority to reserve VRAM, open a FIFO or start DMA.
    [[nodiscard]] Receipt run(frame::Survey &output,const DomainLease<IOMapper> &domain) {
#else
    [[nodiscard]] Receipt run() {
#endif
        const Receipt refused{Progress::refused,vbios::devinit::Result::stale};
        const Receipt uncertain{Progress::isolated,vbios::devinit::Result::badReceipt};
        if (__atomic_exchange_n(&used,true,__ATOMIC_ACQ_REL) || !candidate()) return refused;
#ifdef ORCHARD_PMU_ROUTES
        auto &scan=work.discovery;
        auto separate=[&](const void *addr,size_t bytes) {
            return scan.separate(reinterpret_cast<uintptr_t>(addr),bytes);
        };
        if (!scan.bind(fifoReady,output,work.lease) || !separate(this,sizeof(*this)) ||
            !separate(&domain,sizeof(domain)) || !separate(&work.d.epoch,sizeof(work.d.epoch)) ||
            !separate(work.image.image.p,work.image.image.size) || !separate(&commands,1) ||
            !separate(&work.gate,1) || !scan.current()) return refused;
#endif
#ifdef ORCHARD_COLD_COPY
        work.handoff=ticket;
        if (!work.separateOutputs(reinterpret_cast<uintptr_t>(&output),sizeof(output))) return refused;
        work.report=&output;
        if (!work.separateOutputs(reinterpret_cast<uintptr_t>(this),sizeof(*this)) ||
            !work.separateOutputs(reinterpret_cast<uintptr_t>(&domain),sizeof(domain)) ||
            !work.separateOutputs(reinterpret_cast<uintptr_t>(work.image.image.p),work.image.image.size) ||
            !work.separateOutputs(reinterpret_cast<uintptr_t>(&work.d.epoch),sizeof(work.d.epoch)) ||
            (ticket && !ticket->reserve(work.d))) return refused;
#endif
        IOLockLock(&commands);
#ifdef ORCHARD_COLD_COPY
        bound=ticket;
        if (retired && bound) bound->revoke();
#endif
#ifdef ORCHARD_PMU_POST
        if (live() && domain.same(work.d.mapper)) {
            work.domain=&domain;
            work.service=work.d.owner.getRegistryEntryID();
            work.endpointId=work.d.pci.getRegistryEntryID();
        }
        const bool ready=work.domain && acquire();
#else
        const bool ready=acquire();
#endif
        IOLockUnlock(&commands);
        if (!ready) return attempted ? uncertain : refused;

        // No command lock around ROM comparison, delays or PPWR stores.
        // Retirement can win during any of those operations.
        const auto result=work.run();
        if (result.state==Progress::isolated) return result;
#ifdef ORCHARD_PMU_POST
        if (!bar) return uncertain;
        PostFence post(*this,*bar);
        if (result.state==Progress::completed && !post.observe()) return uncertain;
#endif
        IOLockLock(&commands);
        const bool parked=change<enabled,masked>() && change<masked,0>();
#ifdef ORCHARD_PMU_POST
        if (parked && result.state==Progress::completed) {
            if (post.measured.state==frame::Observation::Complete) {
                auto &record=post.measured.post;
                record.domain=&domain;
                record.service=work.service;
                record.endpoint=work.endpointId;
                record.parkedNs=work.budget.lastNs();
#ifdef ORCHARD_COLD_COPY
                if (ticket) ticket->publish(record,work.d,work.loop,*bar,work.pci);
#endif
            }
            output=post.measured;
#ifdef ORCHARD_PMU_ROUTES
            if (live()) work.discovery.publish();
#endif
        }
#endif
        IOLockUnlock(&commands);
        return parked ? result : uncertain;
    }
};
}
