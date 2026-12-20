// SPDX-License-Identifier: MIT
#pragma once
#if !defined(ORCHARD_COLD_JOB)
#error "Private, non-boot combined worker only"
#endif
#if defined(ORCHARD_COLD_WATCH) && !defined(ORCHARD_COLD_OPEN)
#error "Power registration requires the separate PCI ownership build"
#endif
#include "CopyProvider.hpp"
#include "PmuDecode.hpp"
#include "FifoRegisters.hpp"
#ifdef ORCHARD_COLD_SERVICE
class OrchardGP106ColdService;
#endif

namespace orchard::pascal::copy {
// A rejection leaves the original open with the caller. Once admitted,
// only one side may close. Never expose the ticket, the survey, or the
// two workers independently. Even a verified transfer is only a copy.
enum class Custody { busy, caller, programmerClosed, copyClosed, isolated, reset, failed, unopened };
struct JobReport {
    Custody custody=Custody::busy;
    pmu::Receipt power{pmu::Progress::refused,vbios::devinit::Result::stale};
    Result copy{Exit::refused,{Outcome::refused,kIOReturnNotReady,kIOReturnSuccess},
                PowerDrain::Exit::interrupted};
    bool copied() const {
        return custody==Custody::copyClosed && power.state==pmu::Progress::completed && copy.copied();
    }
};

struct JobGrant {
    Origin origin;
    Allocation allocation;
    HostGrant copy;
    route::Assignment route;
    uint64_t &lead;
    frame::Lease target;
    pmu::Approval firmware;
    pmu::Controls controls;
};

// Wired, one job per open. The board owner retains every object, the
// immutable approval image, and all grant words through the last callback.
// No waiting or releasing resources from a power notification.
template<class Bus>
class ColdJob final {
#ifdef ORCHARD_COLD_SERVICE
    friend class ::OrchardGP106ColdService;
#endif
    enum State : unsigned { fresh, running, pinned, spent };
    unsigned state_=fresh;
    ColdRanges ranges_;
    ColdTicket ticket_;
    pmu::Decode<Bus> power_;
    HostDispatch dispatch_;
    Provider provider_;
    frame::Survey survey_{};
    const frame::Lease target_;
    const pmu::Approval image_;
    Memory &memory_;
    IOSimpleLock &gate_;
    IOLock &commands_;

    bool claim(unsigned prior) {
        return __atomic_compare_exchange_n(&state_,&prior,running,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
    }

    bool protect() {
        auto &r=provider_.reservation_;
        const auto &a=r.allocation_;
        const auto &h=a.hold;
        if (!ranges_.add(*this) || !ranges_.add(memory_) || !ranges_.add(*r.copies_) ||
            !ranges_.add(image_.image.p,image_.image.size) || !ranges_.add(provider_.origin_.domain) ||
            !ranges_.add(h.epoch) || !ranges_.add(h.fifoReady) || !ranges_.add(h.ticket) ||
            !ranges_.add(a.ready) || !ranges_.add(a.reset) || !ranges_.add(a.lead) ||
            !ranges_.add(&gate_,1) || !ranges_.add(&commands_,1) || !ranges_.full()) return false;
        ticket_.ranges_=&ranges_;
        return true;
    }

#ifdef ORCHARD_COLD_OPEN
    bool opening_=false;
    bool admit(uint32_t tag,bool unopened=false) {
#ifdef ORCHARD_COLD_WATCH
        if (!consumeWake()) return false;
#endif
#else
    bool admit(uint32_t tag) {
#endif
        auto &r=provider_.reservation_;
        r.dispatch_=&dispatch_;
        const auto &a=r.allocation_;
        const auto &d=a.device;
        const auto &lane=dispatch_.assignment_.lane;
        const auto channels=dispatch_.assignment_.channels;
        auto &loop=*dispatch_.cold_.loop;
        // Neither the FIFO reservation nor a bare ordinal proves that
        // programming is permitted. Validate both independent inputs.
        return tag && tag!=UINT32_MAX && target_.valid() && target_.command==pmu::Isolation::command &&
            target_.previous<=UINT64_MAX-Reservation::readings-2 &&
            target_.generation==dispatch_.job_.generation && target_.base==a.base &&
            a.command==6 && &dispatch_.lead_==&a.lead && a.instance==lane.instance &&
            lane.instance<route::copies && lane.engine<status::engines &&
            lane.list<channel::fifo::lists && lane.pbdma<status::queues &&
            channels && channels<=channel::fifo::channels && !(channels&(channels-1)) &&
            dispatch_.assignment_.domains.valid() && ticket_.live() && protect() &&
            r.admissible() && r.contract(0) && provider_.attached() &&
#ifdef ORCHARD_COLD_OPEN
            (unopened ? !d.pci.isOpen() : d.pci.isOpen(&d.owner)) &&
#else
            d.pci.isOpen(&d.owner) &&
#endif
            d.owner.getWorkLoop()==&loop && !loop.onThread() && !loop.inGate() &&
            power_.candidate() && r.contract(0) && memory_.protect(ranges_);
    }

    Custody finishOriginal(JobReport &result) {
        auto &r=provider_.reservation_;
        auto &d=r.allocation_.device;
        if (!power_.parked(ticket_,r.bar,dispatch_.cold_.isolation) ||
            !provider_.exact(0) || !dispatch_.held()) return Custody::isolated;
        d.pci.close(&d.owner);
        const bool closed=provider_.closed();
        result.copy.drain=dispatch_.finish(closed);
        return closed ? Custody::programmerClosed : Custody::failed;
    }

    // TOP can disprove a grant while PCI is parked. It cannot establish
    // queue ownership: the copy worker must still read PFIFO independently.
    bool plausibleRoute() const {
        const auto &grant=dispatch_.assignment_;
        const auto &lane=grant.lane;
        const auto &post=survey_.post;
        top::Inventory inventory{};
        if (survey_.state!=frame::Observation::Complete || lane.instance>=top::copies ||
            !(survey_.unshared&(1u<<lane.instance)) || !top::parse(post.devices,inventory) ||
            inventory.present!=survey_.present || !(inventory.present&(1u<<lane.instance))) return false;
        const auto &ce=inventory.copy[lane.instance];
        const auto mask=top::enableMask(post.devices,ce.number);
        return ce.number==lane.engine && ce.list==lane.list && !(inventory.shared&(1u<<ce.list)) &&
            mask==grant.domains.reset && status::Enables{post.mc,post.pb}.ready(mask,lane.pbdma);
    }

    Custody transfer(JobReport &result,uint32_t tag) {
        result.power=power_.run(survey_,provider_.origin_.domain,&ticket_);
#ifdef ORCHARD_COLD_OPEN
        if (opening_ && !power_.attempted) {
            if (power_.bound && ticket_.active()) return Custody::isolated;
            return closeUnchanged(result);
        }
#endif
        if (result.power.state==pmu::Progress::refused && !power_.bound && !power_.attempted)
            return Custody::caller;
        if (result.power.state==pmu::Progress::isolated) return Custody::isolated;
        if (result.power.state==pmu::Progress::completed &&
            plausibleRoute() && dispatch_.receive(ticket_)) {
            result.copy=provider_.runHost(dispatch_,target_.previous+2,tag);
            switch (result.copy.provider) {
                case Exit::refused: break; // the copy never adopted this open
                case Exit::restored: return Custody::copyClosed;
                case Exit::isolated: return Custody::isolated;
                default: return Custody::failed;
            }
        }
        return finishOriginal(result);
    }
public:
    ColdJob(const JobGrant &g,IOWorkLoop &loop,IOSimpleLock &gate,IOLock &commands,
            IODeviceMemory &bar,Memory &memory,Readbacks &copies)
        :ticket_(g.allocation.device.pci,g.allocation.device.owner),
         power_(g.allocation.device,g.target,g.firmware,g.controls,loop,gate,commands),
         dispatch_(g.copy,g.route,ticket_,g.lead,g.allocation,loop,bar),
         provider_(g.origin,g.allocation,g.copy,bar,memory,copies),
         target_(g.target),image_(g.firmware),memory_(memory),gate_(gate),commands_(commands) {}
    ColdJob(const ColdJob &)=delete;
    ColdJob &operator=(const ColdJob &)=delete;
#ifdef ORCHARD_COLD_WATCH
private:
#endif
    [[nodiscard]] unsigned willChange(const IOService *provider) {
        const auto wait=ticket_.willChange(provider);
        if (!wait) ticket_.revoke();
        return wait;
    }
#ifdef ORCHARD_COLD_WATCH
public:
#endif
    void invalidate() { ticket_.revoke(); }

#ifdef ORCHARD_COLD_WATCH
#include "ColdWatch.inc"
#endif

    [[nodiscard]] JobReport run(uint32_t tag) {
        if (!claim(fresh)) return {};
        JobReport result{};
        result.custody=Custody::caller;
        if (admit(tag)) {
            result.custody=transfer(result,tag);
            // Only allocation consults the extra ranges. A refusal can
            // return unused Memory to the caller beyond this job's life.
            memory_.unprotect();
        }
#ifdef ORCHARD_COLD_WATCH
        finishWake(result);
#endif
        ticket_.revoke();
        const bool needsReset=result.custody==Custody::isolated && result.copy.provider==Exit::isolated;
        __atomic_store_n(&state_,needsReset ? pinned : spent,__ATOMIC_RELEASE);
        return result;
    }

#ifdef ORCHARD_COLD_OPEN
#include "ColdOpen.inc"
#endif

    // Copy isolation only. A failed programming step has no proved
    // handoff or safe local recovery. Never reissue a command on either.
    [[nodiscard]] Custody releaseAfterReset() {
        if (!claim(pinned)) return Custody::busy;
        const auto rc=provider_.releaseAfterReset();
#ifdef ORCHARD_COLD_OPEN
        if (opening_ && rc==Exit::retired) provider_.drop();
#endif
#ifdef ORCHARD_COLD_WATCH
        if (rc==Exit::retired) uncertain_=false;
#endif
        const auto next=rc==Exit::isolated ? pinned : spent;
        __atomic_store_n(&state_,next,__ATOMIC_RELEASE);
        return rc==Exit::retired ? Custody::reset :
               rc==Exit::isolated ? Custody::isolated : Custody::failed;
    }
};
}
