// SPDX-License-Identifier: MIT
#include "CopyMemory.hpp"
#include "CopyStatus.hpp"
#include "FifoRegisters.hpp"
#include "QueueBacking.hpp"
#include "DmaWalk.hpp"
#include <IOKit/IOLib.h>
#include <mach/task.h>

namespace orchard::pascal::copy {
static_assert(sizeof(Data)==9*page);
namespace {
// nvgpu reserves the upper 512 MiB for its bootstrap allocator (including
// protected regions). Also keep the lower exclusion from frame::capacity.
constexpr uint64_t bootstrap=512ull<<20;
bool inside(const frame::Capacity &limit,gr::Reservation r,uint64_t alignment) {
    if (limit.addressable<=bootstrap || !r.bytes || ((r.offset|r.bytes)&(alignment-1)))
        return false;
    const auto end=limit.addressable-bootstrap;
    return r.offset>=limit.interior.offset && r.offset<end && r.bytes<=end-r.offset &&
           r.offset+r.bytes<=limit.interior.offset+limit.interior.bytes;
}
uint64_t userd(unsigned channels) {
    return (uint64_t(channels)*channel::userdBytes+page-1)&~uint64_t(page-1);
}

// A host allocation replaces the VRAM reservation, not the physical
// engine inventory, its age, its exclusive queue, or the enable checks.
bool qualify(const frame::Reading &size,const frame::RouteEvidence &e,
             uint64_t generation,uint64_t ticket,unsigned instance,unsigned capacity,
             frame::Capacity &limit,Placement &out) {
    route::Lane lane{};
    if (!frame::capacity(size.first,size.second,limit) ||
        !ticket || generation!=size.second.generation || e.first.generation!=generation ||
        e.first.ordinal!=size.second.ordinal+1 || e.second.ordinal==UINT64_MAX ||
        !route::dedicatedLane(e.first,e.second,instance,capacity,lane) ||
        lane.engine>=status::engines || lane.pbdma>=status::queues || lane.list>=channel::fifo::lists ||
        (e.first.queueInfo&255)>status::queues) return false;
    const auto mask=top::enableMask(e.first.device,lane.engine);
    if (!size.enabled.ready(mask,lane.pbdma)) return false;
    out={generation,ticket,e.second.ordinal,0,{0,0,0,capacity,0,0,0},lane,size.enabled,mask};
    return true;
}
}

bool allocate(const frame::Reading &size,const frame::RouteEvidence &e,const Pool &pool,
              Selection request,unsigned instance,frame::Grant &out) {
    frame::Capacity limit{};
    route::Routes routes{};
    if (!pool.ticket || pool.count>Pool::maximum ||
        !frame::capacity(size.first,size.second,limit) || pool.generation!=size.second.generation ||
        !inside(limit,pool.extent,Pool::unit) ||
        !route::decode(e.first,e.second,routes) || routes.generation!=pool.generation) return false;
    const auto bytes=(userd(routes.capacity)+2*page+Pool::unit-1)&~(Pool::unit-1);
    const auto end=pool.extent.offset+pool.extent.bytes;
    uint64_t next=pool.extent.offset,first=0;
    // Validate the entire ledger even after a fit, including unused entries.
    for (unsigned i=0;i<Pool::maximum;++i) {
        const auto h=pool.held[i];
        if (i>=pool.count) {
            if (h.offset || h.bytes) return false;
            continue;
        }
        if (!h.bytes || ((h.offset|h.bytes)&(Pool::unit-1)) ||
            h.offset<next || h.offset>=end || h.bytes>end-h.offset) return false;
        if (!first && h.offset-next>=bytes) first=next;
        next=h.offset+h.bytes;
    }
    if (!first && end-next>=bytes) first=next;
    if (!first) return false;
    const frame::Grant g{pool.generation,pool.ticket,{first,bytes},routes.capacity,
                         request.channel,request.group,request.runQueue};
    Placement p{};
    if (!place(size,e,g,instance,p)) return false;
    out=g;
    return true;
}

bool place(const frame::Reading &capacity,const frame::RouteEvidence &e,
           frame::Grant g,unsigned instance,Placement &out) {
    frame::Capacity limit{};
    Placement plan{};
    if (!qualify(capacity,e,g.generation,g.ticket,instance,g.channels,limit,plan)) return false;
    const auto range=g.extent;
    if (!inside(limit,range,page)) return false;
    const channel::Slots slots{limit.addressable,range.offset,range.offset+page,
        g.channels,g.channel,g.group,g.runQueue};
    if (!channel::validSlots(slots) || slots.runQueue) return false;
    const auto list=slots.userdPoolVram+userd(g.channels);
    if (list+page>range.offset+range.bytes) return false;
    plan.runlist=list;
    plan.slots=slots;
    out=plan;
    return true;
}

// Keep the reference and all page tables off the kernel stack. Only the
// nine-page copy is described to the mapper, never this allocation.
struct Memory::Reference {
    Trial trial;
    static void *operator new(size_t n) noexcept { return IOMalloc(n); }
    static void operator delete(void *ptr) noexcept {
        bzero(ptr,sizeof(Reference));
        IOFree(ptr,sizeof(Reference));
    }
};

Memory::~Memory() { discard(); }

channel::Binding Memory::binding() const {
    const auto &s=placement_.slots;
    const auto &h=placement_.system;
    if (h.any()) return {placement_.generation,io_[root],io_[ring],h.instance,
        h.userd,s.channel,s.group,s.runQueue,tag_,channel::Target::coherent};
    return {placement_.generation,io_[root],io_[ring],s.instanceVram,
        s.userdPoolVram+s.channel*channel::userdBytes,s.channel,s.group,s.runQueue,tag_};
}

bool Memory::separate(const volatile void *p,size_t n) const {
    return memory_ && controls_.separate(p,n) && apart(p,n,reference_,sizeof(Reference)) &&
        apart(p,n,memory_->getBytesNoCopy(),sizeof(Data));
}

bool Memory::current(Hold h) const {
    return !failed_ && mapper_==&h.mapper && epoch_==&h.epoch && ready_==&h.fifoReady &&
           ticket_==&h.ticket && epoch_!=ready_ && epoch_!=ticket_ && ready_!=ticket_ &&
           __atomic_load_n(epoch_,__ATOMIC_ACQUIRE)==placement_.generation &&
           __atomic_load_n(ready_,__ATOMIC_ACQUIRE)==placement_.generation &&
           __atomic_load_n(ticket_,__ATOMIC_ACQUIRE)==placement_.ticket;
}

IOReturn Memory::prepare(Hold h,const frame::Reading &size,const frame::RouteEvidence &e,
                         frame::Grant g,unsigned instance,uint32_t tag,IOReturn &cleanup) {
    cleanup=cleanup_;
    if (used_) return kIOReturnBusy;
    used_=true;
    if (!tag || tag==UINT32_MAX || !place(size,e,g,instance,placement_)) return kIOReturnBadArgument;
    return allocateData(h,tag,cleanup);
}

IOReturn Memory::prepareSystem(Hold h,const frame::Reading &size,const frame::RouteEvidence &e,
                               uint64_t ticket,unsigned instance,uint32_t tag,IOReturn &cleanup) {
    cleanup=cleanup_;
    if (used_) return kIOReturnBusy;
    used_=true;
    frame::Capacity limit{};
    if (!tag || tag==UINT32_MAX ||
        !qualify(size,e,size.second.generation,ticket,instance,e.second.channels,limit,placement_))
        return kIOReturnBadArgument;
    return allocateData(h,tag,cleanup);
}

IOReturn Memory::allocateData(Hold h,uint32_t tag,IOReturn &cleanup) {
    mapper_=&h.mapper;
    epoch_=&h.epoch;
    ready_=&h.fifoReady;
    ticket_=&h.ticket;
    const auto reject=[&](IOReturn rc) { cleanup=discard(); return rc; };
    if (!current(h)) return reject(kIOReturnNotReady);
    if (!placement_.slots.vramBytes) {
        const auto status=controls_.prepare(h.mapper);
        if (status!=kIOReturnSuccess) return reject(status);
        if (!current(h)) return reject(kIOReturnNotReady);
        placement_.system=controls_.addresses();
        placement_.runlist=placement_.system.list;
    }
    memory_=IOBufferMemoryDescriptor::inTaskWithOptions(kernel_task,kIODirectionInOut,sizeof(Data),page);
    if (!memory_ || memory_->getLength()!=sizeof(Data)) return reject(kIOReturnNoMemory);
    auto dst=memory_->getBytesNoCopy();
    if (!dst || !controls_.separate(dst,sizeof(Data))) return reject(kIOReturnNoMemory);
    bzero(dst,sizeof(Data));
    const auto bits=placement_.system.any()?systemDataBits:vm::dmaBits;
    command_=IODMACommand::withSpecification(kIODMACommandOutputHost64,bits,page,
        IODMACommand::kMapped,sizeof(Data),page,mapper_);
    if (!command_) return reject(kIOReturnNoMemory);
    if (!current(h)) return reject(kIOReturnNotReady);
    auto rc=command_->setMemoryDescriptor(memory_);
    if (rc!=kIOReturnSuccess) return reject(rc);
    prepared_=true;
    rc=vm::walk(*command_,*memory_,io_);
    if (rc!=kIOReturnSuccess) return reject(rc);
    if (placement_.system.any() && !controls_.translate(h.mapper,io_,controls_.data_))
        return reject(kIOReturnIOError);
    Plan plan{placement_.slots,{},tag,placement_.system};
    bcopy(io_,plan.io,sizeof(io_));
    reference_=new Reference;
    if (!reference_) return reject(kIOReturnNoMemory);
    if (!controls_.separate(reference_,sizeof(Reference)) ||
        !apart(dst,sizeof(Data),reference_,sizeof(Reference))) return reject(kIOReturnIOError);
    if (!reference_->trial.prepare(plan)) return reject(kIOReturnBadArgument);
    image_=reference_->trial.reference();
    tag_=tag;
    if (!current(h)) return reject(kIOReturnNotReady);
    bcopy(&image_->host,dst,sizeof(Data));
    rc=command_->synchronize(kIODirectionOut);
    if (rc!=kIOReturnSuccess) return reject(rc);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    rc=verifyInitial(h);
    return rc==kIOReturnSuccess ? rc : reject(rc);
}

bool Memory::directControls(Hold h) const {
    uint64_t now[pages]{};
    return placement_.system.valid() && prepared_ && current(h) &&
        vm::walk(*command_,*memory_,now)==kIOReturnSuccess && !__builtin_memcmp(now,io_,sizeof(now)) &&
        controls_.check(h.mapper,placement_.system,now) && current(h);
}

IOReturn Memory::verifyInitial(Hold h) {
    if (attempted_) return kIOReturnBusy;
    return verify(h,State::initial);
}

IOReturn Memory::verify(Hold h,State expected) {
    if (!prepared_ || !image_ || !current(h)) return fault(kIOReturnNotReady);
    auto rc=command_->synchronize(kIODirectionIn);
    if (rc!=kIOReturnSuccess) return fault(rc);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    uint64_t now[pages]{};
    rc=vm::walk(*command_,*memory_,now);
    if (rc!=kIOReturnSuccess) return fault(rc);
    const auto src=static_cast<const Data *>(memory_->getBytesNoCopy());
    if (!src || __builtin_memcmp(io_,now,sizeof(now)) ||
        (placement_.system.any() ? !controls_.check(h.mapper,placement_.system,now)
                                 : controls_.active_ || !placement_.slots.vramBytes) ||
        reference_->trial.check(*src)!=expected) return fault(kIOReturnIOError);
    return current(h) ? kIOReturnSuccess : fault(kIOReturnNotReady);
}

IOReturn Memory::discard() {
    if (pinned_ || leadHeld_) return kIOReturnBusy;
    mapper_=nullptr;
    epoch_=ready_=ticket_=nullptr;
    image_=nullptr;
    delete reference_;
    reference_=nullptr;
    bzero(io_,sizeof(io_));
    tag_=0;
    placement_={};
    if (command_) {
        if (prepared_) cleanup_=command_->complete();
        prepared_=false;
        if (command_->getMemoryDescriptor()) {
            const auto rc=command_->clearMemoryDescriptor(false);
            if (cleanup_==kIOReturnSuccess) cleanup_=rc;
        }
        command_->release();
        command_=nullptr;
    }
    if (memory_) { memory_->release(); memory_=nullptr; }
    const auto result=controls_.discard();
    if (cleanup_==kIOReturnSuccess) cleanup_=result;
    return cleanup_;
}
}
