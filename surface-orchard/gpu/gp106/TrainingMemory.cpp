#include "TrainingMemory.hpp"
#include "TrainingVM.hpp"
#include "DmaWalk.hpp"
#include "OrchardExpectedWeights.hpp"
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IODMACommand.h>
#include <IOKit/IOLib.h>
#include <libkern/OSByteOrder.h>
#include <mach/task.h>

namespace orchard::pascal {
static_assert(sizeof(step::expected)==steps*sizeof(TrainingMemory::Sample::weightBits));
TrainingMemory::~TrainingMemory() { discard(); }
void TrainingMemory::clearReference() {
    if (!reference_) return;
    bzero(reference_,vm::extent);
    IOFree(reference_,vm::extent);
    reference_=nullptr;
}
IOReturn TrainingMemory::discard() {
    // Covers aliases and member destruction, not just QueueBacking::discard.
    // A live or quarantined queue must retain both mappings until stopped.
    if (claimed_) return kIOReturnBusy;
    if (!memory_) return failed_ ? kIOReturnNotReady : kIOReturnSuccess;
    IOReturn rc=kIOReturnSuccess;
    root_=0;
    bzero(pages_,sizeof(pages_));
    runBase_=0;
    next_=0;
    clearReference();
    if (command_) {
        // clearMemoryDescriptor(true) discards complete()'s unmap result.
        if (prepared_) rc=command_->complete();
        prepared_=false;
        if (command_->getMemoryDescriptor()) {
            IOReturn detach=command_->clearMemoryDescriptor();
            if (rc==kIOReturnSuccess) rc=detach;
        }
        command_->release();
        command_=nullptr;
    }
    if (memory_) { memory_->release(); memory_=nullptr; }
    failed_=rc!=kIOReturnSuccess;
    return rc;
}
IOReturn TrainingMemory::prepare(IOMapper &mapper, uint32_t tag, IOReturn &cleanup) {
    cleanup=kIOReturnSuccess;
    if (failed_) return kIOReturnNotReady;
    if (memory_) return kIOReturnBusy;
    if (!tag || tag>UINT32_MAX-steps) return kIOReturnBadArgument;
    memory_=IOBufferMemoryDescriptor::inTaskWithOptions(kernel_task,kIODirectionInOut,
                                                         vm::extent,page);
    if (!memory_) return kIOReturnNoMemory;
    auto fail = [&](IOReturn rc) { cleanup=discard(); return rc; };
    auto dst=static_cast<uint8_t *>(memory_->getBytesNoCopy());
    if (!dst || memory_->getLength()!=vm::extent) return fail(kIOReturnNoMemory);
    bzero(dst,vm::extent);
    command_=IODMACommand::withSpecification(kIODMACommandOutputHost64,vm::dmaBits,page,
        IODMACommand::kMapped,vm::extent,page,&mapper);
    if (!command_) return fail(kIOReturnNoMemory);
    IOReturn rc=command_->setMemoryDescriptor(memory_);
    if (rc!=kIOReturnSuccess) return fail(rc);
    prepared_=true;
    rc=vm::walk(*command_,*memory_,pages_);
    if (rc!=kIOReturnSuccess) return fail(rc);
    reference_=static_cast<uint8_t *>(IOMalloc(vm::extent));
    if (!reference_) return fail(kIOReturnNoMemory);
    if (!vm::build(pages_,tag,reference_,vm::extent)) return fail(kIOReturnBadArgument);
    bcopy(reference_,dst,vm::extent);
    rc=command_->synchronize(kIODirectionOut);
    if (rc!=kIOReturnSuccess) return fail(rc);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    root_=pages_[vm::root];
    runBase_=tag;
    return kIOReturnSuccess;
}
IOReturn TrainingMemory::checkMapping() {
    if (!prepared_ || !command_ || !memory_ || !root_ || failed_) return kIOReturnNotReady;
    vm::DmaPages current{};
    auto rc=vm::walk(*command_,*memory_,current);
    if (rc!=kIOReturnSuccess) return fault(rc);
    if (root_!=current[vm::root]) return fault(kIOReturnIOError);
    for (unsigned i=0;i<vm::pages;++i)
        if (current[i]!=pages_[i]) return fault(kIOReturnIOError);
    return kIOReturnSuccess;
}
IOReturn TrainingMemory::checkInitialImage() {
    if (!root_ || !reference_ || failed_) return kIOReturnNotReady;
    IOReturn rc=command_->synchronize(kIODirectionIn);
    if (rc!=kIOReturnSuccess) return fault(rc);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    auto dst=static_cast<const uint8_t *>(memory_->getBytesNoCopy());
    if (!vm::initialImage(dst,memory_->getLength(),reference_)) return fault(kIOReturnIOError);
    rc=checkMapping();
    if (rc!=kIOReturnSuccess) return rc;
    clearReference();
    return kIOReturnSuccess;
}
IOReturn TrainingMemory::readStep(unsigned index, Sample &out) {
    if (!rootIOVA()) return kIOReturnNotReady;
    if (index!=next_ || index>=steps) return kIOReturnBadArgument;
    IOReturn rc=command_->synchronize(kIODirectionIn);
    if (rc!=kIOReturnSuccess) return fault(rc);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    auto dst=memory_->getBytesNoCopy();
    if (!dst || memory_->getLength()!=vm::extent) return fault(kIOReturnIOError);
    const auto slot=completion+index*rowStride;
    const uint32_t token=OSReadLittleInt32(dst,slot);
    // No later work should have been queued, even if the current token is absent.
    for (unsigned i=index+1;i<steps;++i)
        if (OSReadLittleInt32(dst,completion+i*rowStride)) return fault(kIOReturnIOError);
    if (!token) return kIOReturnNotReady;
    if (token!=runBase_+index+1) return fault(kIOReturnIOError);
    // A bounce-buffer copy could have passed the weights before the release arrived.
    // Refresh after the exact token; the caller must not have queued the next step.
    rc=command_->synchronize(kIODirectionIn);
    if (rc!=kIOReturnSuccess) return fault(rc);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    Sample verified{};
    verified.token=token;
    for (unsigned i=0;i<32;++i) {
        const uint32_t bits=OSReadLittleInt32(dst,weights+4*i);
        if (bits!=step::expected[index][i]) return fault(kIOReturnIOError);
        verified.weightBits[i]=bits;
    }
    for (unsigned i=0;i<steps;++i) {
        const uint32_t expected=i<=index ? runBase_+i+1 : 0;
        if (OSReadLittleInt32(dst,completion+i*rowStride)!=expected) return fault(kIOReturnIOError);
    }
    out=verified;
    ++next_;
    return kIOReturnSuccess;
}
}
