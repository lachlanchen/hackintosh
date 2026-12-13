// SPDX-License-Identifier: MIT
#pragma once
#include "TrainingLayout.hpp"
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IODMACommand.h>

namespace orchard::pascal::vm {
// Start at offset zero on every walk. A valid byte image alone cannot
// certify the root (which has no parent PTE) or the FIFO allocation.
template <unsigned count>
IOReturn walk(IODMACommand &cmd, IOBufferMemoryDescriptor &memory, uint64_t (&out)[count]) {
    if (cmd.getMemoryDescriptor()!=&memory || memory.getLength()!=count*page)
        return kIOReturnIOError;
    UInt64 offset=0;
    for (unsigned i=0;i<count;++i) {
        IODMACommand::Segment64 seg{};
        UInt32 n=1;
        const auto rc=cmd.gen64IOVMSegments(&offset,&seg,&n);
        if (rc!=kIOReturnSuccess) return rc;
        if (n!=1 || offset!=(i+1)*page || seg.fLength!=page || !seg.fIOVMAddr ||
            seg.fIOVMAddr >= (1ULL<<dmaBits) || (seg.fIOVMAddr & (page-1)))
            return kIOReturnNotAligned;
        out[i]=seg.fIOVMAddr;
    }
    return kIOReturnSuccess;
}
}
