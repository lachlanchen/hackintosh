#include "TrainingMemory.hpp"
#include "TrainingVM.hpp"
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IODMACommand.h>
#include <IOKit/IOLib.h>
#include <libkern/OSByteOrder.h>
#include <mach/task.h>

namespace orchard::pascal {
TrainingMemory::~TrainingMemory() { discard(); }
void TrainingMemory::clearReference() {
    if (!reference_) return;
    bzero(reference_,vm::extent);
    IOFree(reference_,vm::extent);
    reference_=nullptr;
}
IOReturn TrainingMemory::discard() {
    IOReturn rc=kIOReturnSuccess;
    root_=0;
    runBase_=0;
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
    return rc;
}
IOReturn TrainingMemory::prepare(IOMapper &mapper, uint32_t tag) {
    if (memory_) return kIOReturnBusy;
    if (!tag || tag>UINT32_MAX-steps) return kIOReturnBadArgument;
    memory_=IOBufferMemoryDescriptor::inTaskWithOptions(kernel_task,kIODirectionInOut,
                                                         vm::extent,page);
    if (!memory_) return kIOReturnNoMemory;
    auto fail = [&](IOReturn rc) { discard(); return rc; };
    auto dst=static_cast<uint8_t *>(memory_->getBytesNoCopy());
    if (!dst || memory_->getLength()!=vm::extent) return fail(kIOReturnNoMemory);
    bzero(dst,vm::extent);
    command_=IODMACommand::withSpecification(kIODMACommandOutputHost64,vm::dmaBits,page,
        IODMACommand::kMapped,vm::extent,page,&mapper);
    if (!command_) return fail(kIOReturnNoMemory);
    IOReturn rc=command_->setMemoryDescriptor(memory_);
    if (rc!=kIOReturnSuccess) return fail(rc);
    prepared_=true;
    vm::DmaPages dma{};
    UInt64 offset=0;
    for (unsigned i=0;i<vm::pages;++i) {
        IODMACommand::Segment64 seg{};
        UInt32 n=1;
        rc=command_->gen64IOVMSegments(&offset,&seg,&n);
        if (rc!=kIOReturnSuccess) return fail(rc);
        if (n!=1 || seg.fLength!=page || offset!=(i+1)*page) return fail(kIOReturnNotAligned);
        dma[i]=seg.fIOVMAddr;
    }
    reference_=static_cast<uint8_t *>(IOMalloc(vm::extent));
    if (!reference_) return fail(kIOReturnNoMemory);
    if (!vm::build(dma,tag,reference_,vm::extent)) return fail(kIOReturnBadArgument);
    bcopy(reference_,dst,vm::extent);
    rc=command_->synchronize(kIODirectionOut);
    if (rc!=kIOReturnSuccess) return fail(rc);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    root_=dma[vm::root];
    runBase_=tag;
    return kIOReturnSuccess;
}
IOReturn TrainingMemory::checkInitialImage() {
    if (!root_ || !reference_) return kIOReturnNotReady;
    IOReturn rc=command_->synchronize(kIODirectionIn);
    if (rc!=kIOReturnSuccess) return rc;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    auto dst=static_cast<const uint8_t *>(memory_->getBytesNoCopy());
    if (!vm::initialImage(dst,memory_->getLength(),reference_)) return kIOReturnIOError;
    clearReference();
    return kIOReturnSuccess;
}
IOReturn TrainingMemory::readStep(unsigned index, Sample &out) {
    if (!rootIOVA()) return kIOReturnNotReady;
    if (index>=steps) return kIOReturnBadArgument;
    IOReturn rc=command_->synchronize(kIODirectionIn);
    if (rc!=kIOReturnSuccess) return rc;
    auto dst=memory_->getBytesNoCopy();
    const auto slot=completion+index*rowStride;
    const uint32_t token=OSReadLittleInt32(dst,slot);
    if (!token) return kIOReturnNotReady;
    if (token!=runBase_+index+1) return kIOReturnIOError;
    // A bounce-buffer copy could have passed the weights before the release arrived.
    // Refresh after the exact token; the caller must not have queued the next step.
    rc=command_->synchronize(kIODirectionIn);
    if (rc!=kIOReturnSuccess) return rc;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    if (OSReadLittleInt32(dst,slot)!=token) return kIOReturnIOError;
    out.token=token;
    for (unsigned i=0;i<32;++i) out.weightBits[i]=OSReadLittleInt32(dst,weights+4*i);
    return kIOReturnSuccess;
}
}
