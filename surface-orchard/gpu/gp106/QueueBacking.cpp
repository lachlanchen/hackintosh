// SPDX-License-Identifier: MIT
#include "QueueBacking.hpp"
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IODMACommand.h>
#include <IOKit/IOLib.h>
#include <mach/task.h>

namespace orchard::pascal::channel {
namespace {
IOReturn pages(IODMACommand &cmd, uint64_t *out, unsigned count) {
    UInt64 offset=0;
    for (unsigned i=0; i<count; ++i) {
        IODMACommand::Segment64 segment{};
        UInt32 n=1;
        const auto rc=cmd.gen64IOVMSegments(&offset,&segment,&n);
        if (rc!=kIOReturnSuccess) return rc;
        if (n!=1 || offset!=(i+1)*page || segment.fLength!=page || !segment.fIOVMAddr ||
            segment.fIOVMAddr >= (1ULL<<vm::dmaBits) || (segment.fIOVMAddr & (page-1)))
            return kIOReturnNotAligned;
        out[i]=segment.fIOVMAddr;
    }
    return kIOReturnSuccess;
}
}

QueueBacking::~QueueBacking() { discard(); }

IOReturn QueueBacking::discard() {
    if (training_.claimed_) return kIOReturnBusy;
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
    rc=pages(*command_,&mapped.fifoIOVA,1);
    if (rc!=kIOReturnSuccess) return rc;
    // Re-enumerate from offset zero. The original private image independently
    // encodes all pages except the root, which is checked explicitly.
    rc=pages(*training_.command_,mapped.training,vm::pages);
    if (rc!=kIOReturnSuccess) return rc;
    if (mapped.training[vm::root]!=training_.root_) return kIOReturnBadArgument;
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

IOReturn QueueBacking::checkQueue(uint64_t root) {
    if (!backing() || !training_.rootIOVA()) return kIOReturnNotReady;
    const auto rc=root==root_ && training_.rootIOVA()==root ? verifyRing() : kIOReturnIOError;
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
    if (ring_ || training_.prepared_) return kIOReturnBusy;
    if (in.maps.fifoIOVA || !in.routing || !workspace || !in.golden.data) return kIOReturnBadArgument;
    for (uint64_t addr : in.maps.training) if (addr) return kIOReturnBadArgument;
    auto rc=training_.prepare(mapper,in.tag,cleanup);
    if (rc!=kIOReturnSuccess) {
        if (cleanup!=kIOReturnSuccess) poisoned_=true;
        return rc;
    }
    auto abort=[&](IOReturn error) {
        in.maps={};
        cleanup=discard();
        return error;
    };
    rc=allocate(mapper,in.maps);
    if (rc!=kIOReturnSuccess) return abort(rc);
    if (!gr::compose(in,base,overlay,workspace,capacity) ||
        !gr::inspect(in,base,overlay,workspace,capacity)) return abort(kIOReturnBadArgument);

    auto &data=*training_.memory_;
    auto &dma=*training_.command_;
    rc=dma.synchronize(kIODirectionIn);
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
    ++serial_;
    return kIOReturnSuccess;
}
}
