// SPDX-License-Identifier: MIT
#include "QueueBacking.hpp"
#include "DmaWalk.hpp"
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IODMACommand.h>
#include <IOKit/IOLib.h>
#include <mach/task.h>

namespace orchard::pascal::channel {

QueueBacking::~QueueBacking() { discard(); }

IOReturn QueueBacking::discard() {
    if (training_.claimed_ || pinned()) return kIOReturnBusy;
    root_=0;
    identity_={};
    auto rc=training_.discard();
    if (reference_) {
        bzero(reference_,page);
        IOFree(reference_,page);
        reference_=nullptr;
    }
    if (command_) {
        if (prepared_) {
            const auto done=command_->complete();
            if (rc==kIOReturnSuccess) rc=done;
        }
        prepared_=false;
        if (command_->getMemoryDescriptor()) {
            const auto detached=command_->clearMemoryDescriptor();
            if (rc==kIOReturnSuccess) rc=detached;
        }
        command_->release();
        command_=nullptr;
    }
    if (ring_) { ring_->release(); ring_=nullptr; }
    if (rc!=kIOReturnSuccess) poisoned_=true;
    return rc==kIOReturnSuccess && poisoned_ ? kIOReturnNotReady : rc;
}

IOReturn QueueBacking::allocate(IOMapper &mapper, Mappings &mapped) {
    ring_=IOBufferMemoryDescriptor::inTaskWithOptions(kernel_task,kIODirectionInOut,page,page);
    if (!ring_ || !ring_->getBytesNoCopy() || ring_->getLength()!=page) return kIOReturnNoMemory;
    bzero(ring_->getBytesNoCopy(),page);
    command_=IODMACommand::withSpecification(kIODMACommandOutputHost64,vm::dmaBits,page,
        IODMACommand::kMapped,page,page,&mapper);
    if (!command_) return kIOReturnNoMemory;
    auto rc=command_->setMemoryDescriptor(ring_);
    if (rc!=kIOReturnSuccess) return rc;
    prepared_=true;
    uint64_t ringPage[1]{};
    rc=vm::walk(*command_,*ring_,ringPage);
    if (rc!=kIOReturnSuccess) return rc;
    mapped.fifoIOVA=ringPage[0];
    rc=training_.checkMapping();
    if (rc!=kIOReturnSuccess) return rc;
    bcopy(training_.pages_,mapped.training,sizeof(mapped.training));
    for (uint64_t address : mapped.training)
        if (address==mapped.fifoIOVA) return kIOReturnBadArgument;
    reference_=static_cast<uint8_t *>(IOMalloc(page));
    return reference_ ? kIOReturnSuccess : kIOReturnNoMemory;
}

IOReturn QueueBacking::verifyRing() {
    auto rc=command_->synchronize(kIODirectionIn);
    if (rc!=kIOReturnSuccess) return rc;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    auto src=static_cast<const uint8_t *>(ring_->getBytesNoCopy());
    if (!src || ring_->getLength()!=page) return kIOReturnIOError;
    for (unsigned i=0; i<page; ++i)
        if (src[i]!=reference_[i]) return kIOReturnIOError;
    return kIOReturnSuccess;
}

TrainingMemory *QueueBacking::backing() {
    return root_ && !poisoned_ && training_.prepared_ && !training_.failed_ ? &training_ : nullptr;
}

bool QueueBacking::drainRing(uint64_t root) {
    if (!claimed() || checkQueue(root)!=kIOReturnSuccess) return false;
    // Only the immutable ring may be drained here. Never copy host weights
    // over a GPU result. Device-side ordering is the engine owner's job.
    auto p=static_cast<const volatile uint32_t *>(ring_->getBytesNoCopy());
    if (!p || (reinterpret_cast<uintptr_t>(p)&3) || ring_->getLength()!=page) return false;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    const uint32_t first=*p;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    return first==static_cast<uint32_t>(fifoVA+bindOffset);
}

IOReturn QueueBacking::checkQueue(uint64_t root) {
    if (!backing() || !training_.rootIOVA()) return kIOReturnNotReady;
    auto rc=root==root_ && training_.rootIOVA()==root ? verifyRing() : kIOReturnIOError;
    if (rc==kIOReturnSuccess) rc=training_.checkMapping();
    if (rc==kIOReturnSuccess) {
        uint64_t ringPage[1]{};
        rc=vm::walk(*command_,*ring_,ringPage);
        if (rc==kIOReturnSuccess && ringPage[0]!=identity_.fifo) rc=kIOReturnIOError;
    }
    if (rc!=kIOReturnSuccess) {
        root_=0;
        return training_.fault(rc);
    }
    return kIOReturnSuccess;
}

IOReturn QueueBacking::prepare(IOMapper &mapper, gr::Input &in, Image &base, gr::Overlay &overlay,
                               uint8_t *workspace, size_t capacity, IOReturn &cleanup) {
    cleanup=kIOReturnSuccess;
    if (poisoned_ || serial_==UINT64_MAX) return kIOReturnNotReady;
    if (ring_ || training_.prepared_ || pinned()) return kIOReturnBusy;
    if (in.maps.fifoIOVA || !in.routing || !workspace || !in.golden.data) return kIOReturnBadArgument;
    for (uint64_t addr : in.maps.training) if (addr) return kIOReturnBadArgument;
    const auto rc=reserve(mapper,in.tag,in.maps,cleanup);
    if (rc!=kIOReturnSuccess) return rc;
    return compose(in,base,overlay,workspace,capacity,cleanup);
}

IOReturn QueueBacking::reserve(IOMapper &mapper,uint32_t tag,Mappings &maps,IOReturn &cleanup) {
    cleanup=kIOReturnSuccess;
    if (poisoned_ || serial_==UINT64_MAX) return kIOReturnNotReady;
    if (ring_ || training_.prepared_ || pinned()) return kIOReturnBusy;
    auto rc=training_.prepare(mapper,tag,cleanup);
    if (rc!=kIOReturnSuccess) {
        if (cleanup!=kIOReturnSuccess) poisoned_=true;
        return rc;
    }
    rc=allocate(mapper,maps);
    if (rc!=kIOReturnSuccess) {
        maps={};
        cleanup=discard();
    }
    return rc;
}

bool QueueBacking::reserved(uint32_t tag,const Mappings &maps,Held &out) {
    if (root_ || !prepared_ || !command_ || !ring_ || !reference_ || training_.runBase_!=tag ||
        poisoned_ || pinned() || claimed() || training_.checkMapping()!=kIOReturnSuccess ||
        __builtin_memcmp(training_.pages_,maps.training,sizeof(maps.training))) return false;
    uint64_t io[1]{};
    if (vm::walk(*command_,*ring_,io)!=kIOReturnSuccess || io[0]!=maps.fifoIOVA) return false;
    out={training_.memory_,ring_};
    return true;
}

#ifdef ORCHARD_QUEUE_WINDOW
bool QueueBacking::assembled(uint32_t tag,const Mappings &maps,Held &out) {
    if (!root_ || !backing() || pinned() || claimed() || !prepared_ ||
        !command_ || !ring_ || !reference_ || identity_.tag!=tag || !matchesPages(maps) ||
        training_.checkMapping()!=kIOReturnSuccess || verifyRing()!=kIOReturnSuccess) return false;
    uint64_t io[1]{};
    if (vm::walk(*command_,*ring_,io)!=kIOReturnSuccess || io[0]!=maps.fifoIOVA) return false;
    out={training_.memory_,ring_};
    return true;
}
#endif

IOReturn QueueBacking::compose(gr::Input &in,Image &base,gr::Overlay &overlay,
                              uint8_t *workspace,size_t capacity,IOReturn &cleanup) {
    auto abort=[&](IOReturn error) {
        in.maps={};
        cleanup=discard();
        return error;
    };
    if (in.tag!=training_.runBase_ || !gr::compose(in,base,overlay,workspace,capacity) ||
        !gr::inspect(in,base,overlay,workspace,capacity)) return abort(kIOReturnBadArgument);

    auto &data=*training_.memory_;
    auto &dma=*training_.command_;
    auto rc=dma.synchronize(kIODirectionIn);
    if (rc!=kIOReturnSuccess) return abort(rc);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    auto dst=static_cast<uint8_t *>(data.getBytesNoCopy());
    auto ref=training_.reference_;
    if (!vm::initialImage(dst,data.getLength(),ref)) return abort(kIOReturnIOError);

    // Add only the read-only FIFO leaf and the inspected privileged directory.
    // Compare every other byte to the first, independent allocation image.
    constexpr unsigned entry=vm::small*page+8*((fifoVA>>12)&511);
    put64(ref+entry,(in.maps.fifoIOVA>>4)|0x4d);
    if (!vm::initialImage(base.training,sizeof(base.training),ref)) return abort(kIOReturnIOError);
    bcopy(overlay.pd0,ref+vm::pd0*page,page);
    bcopy(base.fifo,reference_,page);
    auto ringData=ring_->getBytesNoCopy();
    if (!ringData || ring_->getLength()!=page) return abort(kIOReturnIOError);
    bcopy(reference_,ringData,page);
    rc=command_->synchronize(kIODirectionOut);
    if (rc!=kIOReturnSuccess) return abort(rc);
    rc=verifyRing();
    if (rc!=kIOReturnSuccess) return abort(rc);
    bcopy(ref+vm::pd0*page,dst+vm::pd0*page,page);
    bcopy(ref+vm::small*page,dst+vm::small*page,page);
    rc=dma.synchronize(kIODirectionOut);
    if (rc!=kIOReturnSuccess) return abort(rc);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    // TrainingRun still has to verify the full initial image before binding.
    root_=training_.root_;
    const auto &s=in.slots;
    identity_={in.generation,root_,in.maps.fifoIOVA,s.instanceVram,
               s.userdPoolVram+userdBytes*s.channel,s.channel,s.group,s.runQueue,in.tag};
    runlistAttempted_=false;
    ++serial_;
    return kIOReturnSuccess;
}
}
