// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "InfraredFrame.h"

namespace orchard::infrared {
// Call only before the receiver starts or after confirmed shutdown. Even
// with a stable page list the prepared command can no longer match it.
template<class Command,class Memory>
bool mapped(const oc_cio2 &ring,uint32_t direction) {
    if (!oc_ir_buffers(&ring)) return false;
    for (unsigned i=0;i<OCIRAllocations;++i) {
        const oc_dma *b=oc_ir_buffer(&ring,i);
        auto cmd=static_cast<Command *>(b->command);
        auto mem=static_cast<Memory *>(b->memory);
        auto bound=[&]() {
            return cmd && mem && cmd->getMemoryDescriptor()==mem &&
                mem->getLength()==uint64_t(b->pages)*4096 && mem->getBytesNoCopy()==b->va;
        };
        if (!bound() || cmd->synchronize(direction)!=0) return false;
        uint64_t offset=0;
        for (unsigned page=0;page<b->pages;++page) {
            typename Command::Segment64 s{};
            uint32_t n=1;
            if (cmd->gen64IOVMSegments(&offset,&s,&n)!=0 || n!=1 || s.fLength!=4096 ||
                s.fIOVMAddr!=b->pa[page] || offset!=uint64_t(page+1)*4096) return false;
        }
        if (!bound()) return false;
    }
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    return true;
}
}
