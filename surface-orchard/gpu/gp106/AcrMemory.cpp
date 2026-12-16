// SPDX-License-Identifier: MIT
#include "AcrMemory.hpp"
#include "DmaWalk.hpp"
#include "PCIState.hpp"
#include <IOKit/IOMapper.h>
#include <IOKit/IOLib.h>
#include <mach/task.h>

namespace orchard::pascal::frame::acr {
Memory::~Memory() { (void)discard(); }

Config Memory::state() {
    auto &d=device_;
    const auto generation=held_.board.generation;
    const auto base=held_.board.base;
    auto &bar=bar_;
#include "BarState.inc"
}

bool Memory::current() {
    if (!mapper_.same(device_.mapper)) return false;
    const auto c=state();
    return c.card && !c.power && c.command==held_.board.command && mapper_.same(device_.mapper);
}

bool Memory::same(const Reservation &r) const {
    const auto &b=held_.board;
    return r.board.generation==b.generation && r.board.previous==b.previous &&
        r.board.base==b.base && r.board.command==b.command &&
        r.ticket==held_.ticket && r.domain==held_.domain && r.tag==held_.tag;
}

bool Memory::translate(Translation &t) {
    channel::QueueBacking::Held held{};
    if (!active_ || !base_ || !current() || !queue_.reserved(held_.tag,maps_,held) ||
        buffer_->getBytesNoCopy()!=base_ ||
        (reinterpret_cast<uintptr_t>(base_)&(page-1))) return false;
    uint64_t io[count]{};
    if (vm::walk(*cmd_,*buffer_,io)!=kIOReturnSuccess) return false;
    auto &mapper=device_.mapper;
    for (unsigned n=0;n<total;++n) {
        const auto addr=n<count ? io[n] : n==total-1 ?
            maps_.fifoIOVA : maps_.training[n-count];
        if (!addr || addr>=(uint64_t(1)<<vm::dmaBits) || addr%page) return false;
        const auto p=mapper.mapToPhysicalAddress(addr);
        if (!p || p%page || mapper.mapToPhysicalAddress(addr+page-1)!=p+page-1)
            return false;
        // The CPU descriptor and both ends of the device page must agree.
        // Do not assume different commands imply different backing.
        auto *memory=n<count ? buffer_ : n==total-1 ? held.fifo : held.data;
        const unsigned index=n<count ? n : n==total-1 ? 0 : n-count;
        const unsigned length=n<count ? extent : n==total-1 ? page : vm::extent;
        IOByteCount bytes=0;
        if (!memory || memory->getLength()!=length ||
            memory->getPhysicalSegment(index*page,&bytes,kIOMemoryMapperNone)!=p ||
            bytes<page || bytes>length-index*page) return false;
        for (unsigned i=0;i<n;++i)
            if (addr==t.device[i] || p==t.physical[i]) return false;
        t.device[n]=addr;
        t.physical[n]=p;
    }
    return current();
}

bool Memory::stable() {
    Translation now{};
    return translate(now) && !__builtin_memcmp(now.device,initial_.device,sizeof(now.device)) &&
           !__builtin_memcmp(now.physical,initial_.physical,sizeof(now.physical));
}

IOReturn Memory::verify() {
    if (!stable()) return kIOReturnNotReady;
    const auto rc=cmd_->synchronize(kIODirectionIn);
    if (rc!=kIOReturnSuccess) return rc;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    const auto &ref=stage_->bootstrap;
    if (!stable() || __builtin_memcmp(base_,ref.loadPages,sizeof(ref.loadPages)) ||
        __builtin_memcmp(base_+sizeof(ref.loadPages),ref.unloadPages,sizeof(ref.unloadPages)) ||
        !space_.inspect(pins_,stage_->mirror) || !current()) return kIOReturnIOError;
    return kIOReturnSuccess;
}

IOReturn Memory::prepare(const Reservation &r,Reading sample,Grant g,const firmware::Components &files) {
    if (taken_) return kIOReturnBusy;
    taken_=true;
    held_=r;
    const auto &b=held_.board;
    if (!b.valid() || !r.ticket || !r.domain || b.generation!=g.generation ||
        sample.first.ordinal!=b.previous+1 || sample.second.ordinal!=b.previous+2)
        return kIOReturnBadArgument;
    if (!mapper_.acquire(device_.mapper) || !current()) return kIOReturnNotReady;
    auto rc=queue_.reserve(device_.mapper,r.tag,maps_,cleanup_);
    if (rc!=kIOReturnSuccess) return rc;
    if (!current()) return kIOReturnNotReady;
    stage_=static_cast<Staging *>(IOMalloc(sizeof(Staging)));
    if (!stage_) return kIOReturnNoMemory;
    bzero(stage_,sizeof(Staging));
    buffer_=IOBufferMemoryDescriptor::inTaskWithOptions(kernel_task,kIODirectionInOut,extent,page);
    if (!buffer_ || buffer_->getLength()!=extent ||
        !(base_=static_cast<uint8_t *>(buffer_->getBytesNoCopy()))) return kIOReturnNoMemory;
    if (!current()) return kIOReturnNotReady;
    cmd_=IODMACommand::withSpecification(kIODMACommandOutputHost64,vm::dmaBits,page,
        IODMACommand::kMapped,extent,page,&device_.mapper);
    if (!cmd_) return kIOReturnNoMemory;
    if (!current()) return kIOReturnNotReady;
    rc=cmd_->setMemoryDescriptor(buffer_);
    if (rc!=kIOReturnSuccess) return rc;
    active_=true;
    if (!translate(initial_)) return kIOReturnNotAligned;
    pins_={b.generation,r.ticket,r.domain,{},initial_.device[count-1]};
    for (unsigned n=0;n<count-1;++n) pins_.load[n]=initial_.device[n];
    const auto &layout=stage_->layout;
    const auto &ref=stage_->bootstrap;
    static_assert(sizeof(ref.loadPages)+sizeof(ref.unloadPages)==extent);
    if (!space_.prepare(sample.first,sample.second,g,pins_,stage_->layout,stage_->mirror) ||
        !firmware::stageBootstrap(files,layout.banks,layout.images,stage_->bootstrap))
        return kIOReturnBadArgument;
    if (!stable()) return kIOReturnNotReady;
    bcopy(ref.loadPages,base_,sizeof(ref.loadPages));
    bcopy(ref.unloadPages,base_+sizeof(ref.loadPages),sizeof(ref.unloadPages));
    rc=cmd_->synchronize(kIODirectionOut);
    if (rc!=kIOReturnSuccess) return rc;
    rc=verify();
    ready_=rc==kIOReturnSuccess;
    return rc;
}

const Staging *Memory::check(const Reservation &r) {
    if (!ready_ || !same(r) || verify()!=kIOReturnSuccess) {
        ready_=false;
        return nullptr;
    }
    return stage_;
}

IOReturn Memory::discard() {
    taken_=true;
    ready_=false;
    space_.cancel();
    if (cmd_) {
        if (active_) cleanup_=cmd_->complete();
        active_=false;
        if (cmd_->getMemoryDescriptor()) {
            const auto detach=cmd_->clearMemoryDescriptor(false);
            if (cleanup_==kIOReturnSuccess) cleanup_=detach;
        }
        cmd_->release();
        cmd_=nullptr;
    }
    if (buffer_) {
        buffer_->release();
        buffer_=nullptr;
    }
    if (stage_) {
        bzero(stage_,sizeof(Staging));
        IOFree(stage_,sizeof(Staging));
        stage_=nullptr;
    }
    base_=nullptr;
    bar_=nullptr;
    initial_={};
    pins_={};
    held_={};
    maps_={};
    const auto drop=queue_.discard();
    if (cleanup_==kIOReturnSuccess) cleanup_=drop;
    mapper_.retire();
    return cleanup_;
}
}
