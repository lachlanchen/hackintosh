// SPDX-License-Identifier: MIT
#include "CopyProvider.hpp"
#include "PCIState.hpp"
#include "FifoRegisters.hpp"
#include <IOKit/IOMapper.h>
#include <kern/clock.h>
#if !defined(ORCHARD_COPY_CARD) || defined(ORCHARD_CAPACITY_ONLY)
#error "The copy provider is not a qualification driver"
#endif

#ifdef ORCHARD_COLD_COPY
namespace orchard::pascal {
unsigned ColdTicket::willChange(const IOService *provider) {
    if (provider==&parent_) return power_.will(copy::HostDispatch::nowNs());
    revoke();
    return 0;
}
}
#endif

namespace orchard::pascal::copy {
namespace {
constexpr Report refused{Outcome::refused,kIOReturnNotReady,kIOReturnSuccess};

Config inspect(const frame::Device &d,uint64_t generation,uint32_t base,IODeviceMemory *bar) {
#ifdef ORCHARD_NESTED_COPY
    auto pollingState=[&] { return copyConfig(d,generation); };
#endif
#include "BarState.inc"
}
}

uint64_t HostDispatch::nowNs() {
    uint64_t ticks=0,ns=0;
    clock_get_uptime(&ticks);
    absolutetime_to_nanoseconds(ticks,&ns);
    return ns;
}

#ifndef ORCHARD_COLD_COPY
unsigned HostDispatch::willChange(const IOService *source) {
    if (source==&parent_) return power_.will(nowNs());
    invalidate();
    return 0;
}
#endif

PowerDrain::Exit HostDispatch::finish(bool clean) {
    // No late acknowledgement for an isolated job. An independent
    // reset owner is still needed even if macOS later reports a wake.
    if (!clean) {
        power_.retire();
        return PowerDrain::Exit::interrupted;
    }
#ifdef ORCHARD_COLD_JOB
    return power_.leaveChecked(nowNs,[&] {
        return !parent_.isInactive() && !owner_.isInactive() && owner_.getProvider()==&parent_ &&
               !parent_.isOpen() && cold_.token && cold_.token->live();
    },[&] { return parent_.acknowledgePowerChange(&owner_)==kIOReturnSuccess; });
#else
    return power_.leave(nowNs,[&] {
        return !parent_.isInactive() && !owner_.isInactive() && owner_.getProvider()==&parent_ &&
               !parent_.isOpen(&owner_) && parent_.acknowledgePowerChange(&owner_)==kIOReturnSuccess;
    });
#endif
}

bool HostDispatch::fresh() {
    // Bound all setup to one runlist interval. This is admission only;
    // expiry must not interfere with stopping DMA or releasing mappings.
    const auto now=nowNs();
    if (!post_.parkedNs || post_.parkedNs>issued_ || now<last_ ||
        now-post_.parkedNs>=channel::Runlist::budgetUs*1000) return false;
    last_=now;
    return true;
}

#ifdef ORCHARD_COLD_COPY
bool HostDispatch::accessible() const {
    return cold_.token && cold_.token->live() && power_.restoring(nowNs) && cold_.token->live();
}

bool HostDispatch::held() const {
    return cold_.token && cold_.token->live() && cold_.owner==&owner_ && cold_.parent==&parent_ &&
        cold_.loop && owner_.getWorkLoop()==cold_.loop &&
        !cold_.loop->onThread() && !cold_.loop->inGate() &&
        parent_.isOpen(&owner_) && accessible();
}
#endif

bool HostDispatch::begin(const HostGrant &job,const Allocation &a,const Origin &source,uint64_t previous) {
    const auto &lane=assignment_.lane;
    const unsigned channels=assignment_.channels;
    if (__atomic_exchange_n(&used_,true,__ATOMIC_ACQ_REL) ||
        &a.device.pci!=&parent_ || &a.device.owner!=&owner_ ||
#ifdef ORCHARD_COLD_COPY
        cold_.epoch!=&a.device.epoch || a.command!=6 || !held() ||
#endif
        &lead_!=&a.lead || !job.ticket || job.ticket!=job_.ticket ||
        !job.generation || job.generation!=job_.generation ||
        post_.domain!=&source.domain || !source.domain.same(a.device.mapper) ||
        post_.service!=source.service || post_.endpoint!=source.endpoint ||
        post_.generation!=job.generation || post_.base!=a.base ||
        post_.ordinal!=previous || previous<2 ||
        a.instance!=lane.instance || lane.instance>=route::copies ||
        lane.engine>=status::engines || lane.pbdma>=status::queues ||
        lane.list>=channel::fifo::lists || !assignment_.domains.valid() ||
        !channels || channels>channel::fifo::channels || (channels&(channels-1)) ||
        previous>UINT64_MAX-Reservation::readings || !fresh()) return false;
    // Two capacity reads and two route reads. Earlier epochs and reused
    // evidence may have exactly the same register contents.
    ordinal_=previous+4;
#ifdef ORCHARD_COLD_COPY
    // Decode reserved this same window before touching PCI. Do not
    // admit a second window in the handoff, even for the same owner.
    return power_.running();
#else
    return power_.enter();
#endif
}

// Compare new observations before any channel mapping. The post table
// supplies no PFIFO information: that must come from two fresh reads and
// the independently reserved assignment, even if every word matches.
bool HostDispatch::continuous(const frame::Reading &r,const frame::RouteEvidence &e) const {
    const auto &p=post_;
    return p.generation==r.second.generation && p.ordinal+1==r.first.ordinal &&
        r.second.ordinal+1==e.first.ordinal && e.second.ordinal==ordinal_ &&
        p.boot0==r.second.boot0 && p.sizeWord==r.second.sizeWord &&
        p.posted==r.posted && p.mc==r.enabled.mc && p.pb==r.enabled.pb &&
        !__builtin_memcmp(p.devices,e.second.device,sizeof(p.devices));
}

bool HostDispatch::approve(const Placement &p) {
    const auto &s=p.slots;
    if (!ordinal_ || published_ || p.ordinal!=ordinal_ || p.generation!=job_.generation ||
        p.ticket!=job_.ticket || !(p.lane==assignment_.lane) ||
        p.engineMask!=assignment_.domains.reset || !p.enabled.ready(p.engineMask,p.lane.pbdma) ||
        s.capacity!=assignment_.channels || s.channel || s.group || s.runQueue ||
        s.vramBytes || s.instanceVram || s.userdPoolVram ||
        !p.system.valid() || p.system.list!=p.runlist || !fresh() || !power_.running()) return false;
    uint64_t empty=0;
    published_=__atomic_compare_exchange_n(&lead_,&empty,job_.ticket,false,
                                           __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
    return published_ && power_.running();
}

bool HostDispatch::withdraw() {
    if (!published_) return true;
    // Revocation is not reset evidence. In particular, never clear a
    // different owner's permission or release an isolated mapping here.
    auto ticket=job_.ticket;
    return __atomic_compare_exchange_n(&lead_,&ticket,uint64_t(0),false,
                                       __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
}

Provider::Provider(Origin origin,Allocation a,const Pool &pool,IODeviceMemory &bar,
                   Memory &memory,Readbacks &copies)
    :origin_(origin),reservation_(a,pool,bar),session_(reservation_,memory,copies) {
    reservation_.storage_=this;
    reservation_.length_=sizeof(*this);
    reservation_.backing_=&memory;
    reservation_.copies_=&copies;
    reservation_.domain_=&origin_.domain;
}

Provider::Provider(Origin origin,Allocation a,HostGrant host,IODeviceMemory &bar,
                   Memory &memory,Readbacks &copies)
    :Provider(origin,a,Pool{host.generation,host.ticket,{},0,{}},bar,memory,copies) {
    reservation_.system_=true;
}

bool Provider::claim(State state) {
    unsigned before=unsigned(state);
    return __atomic_compare_exchange_n(&state_,&before,unsigned(State::running),false,
                                       __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
}

Exit Provider::finish(State state,Exit result) {
    __atomic_store_n(&state_,unsigned(state),__ATOMIC_RELEASE);
    return result;
}

bool Provider::attached() const {
    const auto &d=reservation_.allocation_.device;
    const auto &o=origin_;
    return o.service && o.endpoint && o.domain.same(d.mapper) && o.service!=o.endpoint &&
        o.endpoint!=o.mapper && o.service!=o.mapper &&
        __atomic_load_n(&d.epoch,__ATOMIC_ACQUIRE)==reservation_.pool_.generation &&
        !d.owner.isInactive() && !d.pci.isInactive() && !d.mapper.isInactive() &&
        d.owner.getProvider()==&d.pci && d.owner.getRegistryEntryID()==o.service &&
        d.pci.getRegistryEntryID()==o.endpoint && d.mapper.getRegistryEntryID()==o.mapper;
}

bool Provider::closed() const {
    const auto &a=reservation_.allocation_;
    auto &pci=a.device.pci;
    if (!attached() || pci.isOpen()) return false;
#ifdef ORCHARD_COLD_COPY
    auto accessible=[&] { return reservation_.dispatch_ && reservation_.dispatch_->accessible(); };
    if (!accessible()) return false;
#endif
    const auto state=pciState(&pci);
    return dmaIdle(state) && (state.command|6u)==a.command &&
#ifdef ORCHARD_COLD_COPY
        accessible() && reservation_.dispatch_->cold_.isolation.copyState(pci,0) &&
        accessible() &&
#endif
        pci.configRead32(kIOPCIConfigBaseAddress0)==a.base &&
#ifdef ORCHARD_COLD_COPY
        accessible() &&
#endif
        !pci.isOpen() && attached();
}

bool Provider::exact(uint16_t command) const {
    const auto &a=reservation_.allocation_;
    return attached() &&
#ifdef ORCHARD_COLD_COPY
        reservation_.dispatch_ && reservation_.dispatch_->held() &&
        reservation_.dispatch_->cold_.isolation.copyState(a.device.pci,command) &&
        reservation_.dispatch_->accessible() &&
#endif
        same(inspect(a.device,reservation_.pool_.generation,
                                    a.base,&reservation_.bar),{true,command,0}) &&
#ifdef ORCHARD_COLD_COPY
        reservation_.dispatch_->accessible() &&
#endif
        attached();
}

void Provider::pin() {
    const auto &d=reservation_.allocation_.device;
    d.owner.retain();
    d.pci.retain();
    d.mapper.retain();
    reservation_.bar.retain();
}

void Provider::drop() {
    const auto &d=reservation_.allocation_.device;
    reservation_.bar.release();
    d.mapper.release();
    d.pci.release();
    d.owner.release();
}

bool Provider::changeDecode(bool enable) {
    const auto &a=reservation_.allocation_;
    const uint16_t idle=a.command&~6u,decoded=idle|2;
    if (!exact(enable ? idle : decoded) || (enable && !reservation_.permitted(0)))
        return false;
#ifdef ORCHARD_COLD_COPY
    auto accessible=[&] {
        return reservation_.dispatch_->accessible() &&
            __atomic_load_n(&a.device.epoch,__ATOMIC_ACQUIRE)==reservation_.pool_.generation;
    };
    auto granted=[&] {
        return reservation_.dispatch_->held() &&
            __atomic_load_n(&a.device.epoch,__ATOMIC_ACQUIRE)==reservation_.pool_.generation &&
            (!enable || reservation_.permitted(0));
    };
    auto &pci=a.device.pci;
    const bool ok=enable ? changeCommand<0,2>(pci,granted,accessible) :
                           changeCommand<2,0>(pci,granted,accessible);
    return ok && exact(enable ? decoded : idle);
#else
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    const bool prior=a.device.pci.setMemoryEnable(enable);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    return prior!=enable && exact(enable ? decoded : idle);
#endif
}

Exit Provider::close(bool verify) {
    const auto &d=reservation_.allocation_.device;
    const bool owned=d.pci.isOpen(&d.owner);
    if (owned) d.pci.close(&d.owner);
    const bool ok=owned && !d.pci.isOpen(&d.owner) && (!verify || closed());
    drop();
    return finish(State::spent,ok ? Exit::restored : Exit::failed);
}

Report Provider::review(Scheduler &scheduler,uint64_t previous,uint32_t tag) {
    auto &r=reservation_;
    if (!r.survey(previous)) return refused;
    Placement plan{};
    const uint16_t decoded=r.allocation_.command&~4u;
    auto &m=session_.memory_;
    if (r.system_) {
        if (!r.allowsSlots(r.routes_) || !exact(decoded) || !r.permitted(0)) return refused;
        IOReturn cleanup=kIOReturnSuccess;
        const auto rc=m.prepareSystem(r.allocation_.hold,r.size_,r.routes_,r.pool_.ticket,
                                      r.allocation_.instance,tag,cleanup);
        if (rc!=kIOReturnSuccess) return {Outcome::refused,rc,cleanup};
        plan=m.placement_;
    } else if (!place(r.size_,r.routes_,r.grant_,r.allocation_.instance,plan)) return refused;
    auto report=refused;
    if (r.permitted(0) && exact(decoded) && r.permitted(0) && scheduler.approve(plan) &&
        r.intact() && exact(decoded) && r.intact())
        report=session_.execute(tag,r.system_?&plan:nullptr);
    // A refused approval or a lost lease can precede Session's first
    // action. Only release pages this call allocated, never a live DMA job.
    if (r.system_ && m.prepared() && report.transfer!=Outcome::isolated)
        report.cleanup=m.discard();
    return report;
}

Exit Provider::release(const Report &report) {
    if (report.transfer==Outcome::isolated) return finish(State::dma,Exit::isolated);
    if (!changeDecode(false)) return finish(State::decode,Exit::isolated);
    return close(true);
}

Result Provider::run(Scheduler &scheduler,uint64_t previous,uint32_t tag) {
    return runOnce(scheduler,nullptr,previous,tag);
}

Result Provider::runHost(HostDispatch &dispatch,uint64_t previous,uint32_t tag) {
    return runOnce(dispatch,&dispatch,previous,tag);
}

Result Provider::runOnce(Scheduler &scheduler,HostDispatch *host,uint64_t previous,uint32_t tag) {
    if (!claim(State::fresh)) return {Exit::busy,refused};
#ifdef ORCHARD_COLD_COPY
    constexpr auto unclaimed=PowerDrain::Exit::interrupted;
    if (!host) return {finish(State::spent,Exit::refused),refused,unclaimed};
#else
    constexpr auto unclaimed=PowerDrain::Exit::complete;
#endif
    const auto &a=reservation_.allocation_;
    if (host) {
        const auto &pool=reservation_.pool_;
        if (!reservation_.system_ ||
#ifdef ORCHARD_COLD_COPY
            host->cold_.bar!=&reservation_.bar ||
#endif
            !host->begin({pool.generation,pool.ticket},a,origin_,previous))
            return {finish(State::spent,Exit::refused),refused,unclaimed};
        reservation_.dispatch_=host;
    }
    auto result=runAdmitted(scheduler,host,previous,tag);
    if (host) {
        const bool closed=result.provider==Exit::restored;
#ifdef ORCHARD_COLD_COPY
        // A refused adoption leaves the open and any deferred notification
        // with the programming owner. Do not send an ack or return to idle.
        if (result.provider==Exit::refused) return {Exit::refused,result.job,unclaimed};
        constexpr bool idle=false;
#else
        const bool idle=result.provider==Exit::refused;
#endif
        result.drain=host->finish((closed || idle) && result.job.cleanup==kIOReturnSuccess);
    }
    return result;
}

Result Provider::runAdmitted(Scheduler &scheduler,HostDispatch *host,uint64_t previous,uint32_t tag) {
    const auto &a=reservation_.allocation_;
#ifndef ORCHARD_COLD_COPY
    const auto &d=a.device;
#endif
    if (previous>UINT64_MAX-Reservation::readings || !tag || tag==UINT32_MAX ||
        !a.base || (a.base&0xffffffu) ||
        !reservation_.admissible() || !reservation_.permitted(0) ||
#ifdef ORCHARD_COLD_COPY
        !exact(0))
#else
        !closed())
#endif
        return {finish(State::spent,Exit::refused),refused};
    // In the combined build, take custody of the original PCI open only
    // after the caller and the parked hardware match. A refusal before
    // this point leaves the programming owner responsible for it.
    pin();
#ifndef ORCHARD_COLD_COPY
    if (!reservation_.permitted(0) || !closed() || !d.pci.open(&d.owner)) {
        drop();
        return {finish(State::spent,Exit::refused),refused};
    }
#endif
    if (!reservation_.permitted(0) || !exact(a.command&~6u)) return {close(true),refused};
    if (!changeDecode(true)) return {finish(State::decode,Exit::isolated),refused};
    auto report=review(scheduler,previous,tag);
    if (host && !host->withdraw() && report.cleanup==kIOReturnSuccess)
        report.cleanup=kIOReturnNotReady;
    return {release(report),report};
}

Exit Provider::releaseAfterReset() {
    const bool dma=claim(State::dma);
    if (!dma && !claim(State::decode)) return Exit::busy;
    if (!reservation_.resetConfirmed())
        return finish(dma ? State::dma : State::decode,Exit::isolated);
    bool clean=true;
    if (dma) {
        const auto result=session_.releaseAfterReset();
        if (result.bar==Card::Cleanup::refused) return finish(State::dma,Exit::isolated);
        clean=result.bar==Card::Cleanup::released && result.dma==kIOReturnSuccess;
    }
    // A reset ends the old epoch. Never write the old PCI command to the
    // new device, or interpret a successful cleanup as a completed copy.
    const auto result=close(false);
    return clean && result==Exit::restored ? Exit::retired : Exit::failed;
}
}
