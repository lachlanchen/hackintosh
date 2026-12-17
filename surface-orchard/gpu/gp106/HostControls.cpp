// SPDX-License-Identifier: MIT
#include "HostControls.hpp"
#include "DmaWalk.hpp"
#include <IOKit/IOLib.h>
#include <IOKit/IOMapper.h>
#include <mach/task.h>

namespace orchard::pascal::copy {
// IODMACommand may satisfy address restrictions with a bounce buffer.
// That works for stopped data transfers, not a live split-owner USERD.
bool HostControls::direct(IOMapper &mapper,uint64_t (&physical)[count]) const {
    if (!active_ || mapper.getPageSize()!=page || !addresses().valid() ||
        !buffer_ || buffer_->getLength()!=bytes || buffer_->getBytesNoCopy()!=base_ ||
        !base_ || (reinterpret_cast<uintptr_t>(base_)&(page-1))) return false;
    for (unsigned i=0;i<count;++i) {
        IOByteCount span=0;
        const auto host=buffer_->getPhysicalSegment(i*page,&span,kIOMemoryMapperNone);
        if (!host || (host&(page-1)) || span<page || span>bytes-i*page ||
            mapper.mapToPhysicalAddress(bus_[i])!=host ||
            mapper.mapToPhysicalAddress(bus_[i]+page-1)!=host+page-1) return false;
        for (unsigned j=0;j<i;++j) if (host==physical[j]) return false;
        physical[i]=host;
    }
    return true;
}

IOReturn HostControls::prepare(IOMapper &mapper) {
    if (active_ || buffer_ || cmd_) return kIOReturnBusy;
    if (mapper.getPageSize()!=page) return kIOReturnNotAligned;
    buffer_=IOBufferMemoryDescriptor::inTaskWithOptions(kernel_task,kIODirectionInOut,bytes,page);
    if (!buffer_ || buffer_->getLength()!=bytes) return kIOReturnNoMemory;
    base_=static_cast<uint8_t *>(buffer_->getBytesNoCopy());
    if (!base_) return kIOReturnNoMemory;
#ifdef ORCHARD_COLD_JOB
    if (reinterpret_cast<uintptr_t>(base_)%page || (ranges_ && !ranges_->separate(base_,bytes)))
        return kIOReturnIOError;
#endif
    bzero(base_,bytes);
    cmd_=IODMACommand::withSpecification(kIODMACommandOutputHost64,systemDataBits,page,
        IODMACommand::kMapped,bytes,page,&mapper);
    if (!cmd_) return kIOReturnNoMemory;
    auto rc=cmd_->setMemoryDescriptor(buffer_);
    if (rc!=kIOReturnSuccess) return rc;
    active_=true;
    rc=vm::walk(*cmd_,*buffer_,bus_);
    if (rc!=kIOReturnSuccess) return rc;
    if (!direct(mapper,physical_)) return kIOReturnIOError;
    return cmd_->synchronize(kIODirectionOut);
}

bool HostControls::check(IOMapper &mapper,SystemPages expected,const uint64_t (&io)[pages]) const {
    uint64_t now[count]{},host[count]{};
    if (!active_ || !cmd_ || !buffer_ || !expected.valid() ||
        expected.instance!=bus_[0] || expected.userd!=bus_[1] || expected.list!=bus_[2] ||
        vm::walk(*cmd_,*buffer_,now)!=kIOReturnSuccess ||
        __builtin_memcmp(now,bus_,sizeof(now)) || !direct(mapper,host) ||
        __builtin_memcmp(host,physical_,sizeof(host))) return false;
    uint64_t data[pages]{};
    return translate(mapper,io,data) && !__builtin_memcmp(data,data_,sizeof(data));
}

// Disjoint IOVAs alone do not exclude two aliases for one host page.
// A synchronized payload may be bounced, but its backing must not move.
bool HostControls::translate(IOMapper &mapper,const uint64_t (&io)[pages],uint64_t (&data)[pages]) const {
    if (!active_ || mapper.getPageSize()!=page) return false;
    for (unsigned i=0;i<pages;++i) {
        if (!io[i] || io[i]>=(1ull<<systemDataBits) || (io[i]&(page-1))) return false;
        data[i]=mapper.mapToPhysicalAddress(io[i]);
        if (!data[i] || (data[i]&(page-1)) ||
            mapper.mapToPhysicalAddress(io[i]+page-1)!=data[i]+page-1) return false;
        for (unsigned j=0;j<i;++j) if (data[i]==data[j]) return false;
        for (unsigned j=0;j<count;++j)
            if (io[i]==bus_[j] || data[i]==physical_[j]) return false;
    }
    return true;
}

IOReturn HostControls::discard() {
    IOReturn rc=kIOReturnSuccess;
    if (cmd_) {
        if (active_) rc=cmd_->complete();
        active_=false;
        if (cmd_->getMemoryDescriptor()) {
            const auto drop=cmd_->clearMemoryDescriptor(false);
            if (rc==kIOReturnSuccess) rc=drop;
        }
        cmd_->release();
        cmd_=nullptr;
    }
    if (buffer_) { buffer_->release(); buffer_=nullptr; }
    base_=nullptr;
    bzero(bus_,sizeof(bus_));
    bzero(physical_,sizeof(physical_));
    bzero(data_,sizeof(data_));
    return rc;
}

#ifdef ORCHARD_COLD_JOB
void *Payload::currentAddress() const {
    return descriptor && address_ && descriptor->getLength()==sizeof(Data) &&
           descriptor->getBytesNoCopy()==address_ ? address_ : nullptr;
}
#endif

IOReturn Payload::reserve(IOMapper &mapper,const HostControls &controls,bool system) {
    if (descriptor || command || prepared) return kIOReturnBusy;
    if (system!=controls.active_) return kIOReturnNotReady;
    descriptor=IOBufferMemoryDescriptor::inTaskWithOptions(kernel_task,kIODirectionInOut,sizeof(Data),page);
    if (!descriptor || descriptor->getLength()!=sizeof(Data)) return kIOReturnNoMemory;
    auto dst=descriptor->getBytesNoCopy();
    if (!dst || !controls.separate(dst,sizeof(Data))) return kIOReturnNoMemory;
#ifdef ORCHARD_COLD_JOB
    if (reinterpret_cast<uintptr_t>(dst)%page ||
        (controls.ranges_ && !controls.ranges_->separate(dst,sizeof(Data)))) return kIOReturnIOError;
    address_=dst;
#endif
    bzero(dst,sizeof(Data));
    const auto bits=system ? uint8_t{systemDataBits} : uint8_t{vm::dmaBits};
    command=IODMACommand::withSpecification(kIODMACommandOutputHost64,bits,page,
        IODMACommand::kMapped,sizeof(Data),page,&mapper);
    return command ? kIOReturnSuccess : kIOReturnNoMemory;
}

IOReturn Payload::map(IOMapper &mapper,HostControls &controls) {
    if (!command || !descriptor || prepared) return kIOReturnNotReady;
    auto rc=command->setMemoryDescriptor(descriptor);
    if (rc!=kIOReturnSuccess) return rc;
    prepared=true;
    rc=vm::walk(*command,*descriptor,io);
    if (rc!=kIOReturnSuccess) return rc;
    if (controls.active_ && !controls.translate(mapper,io,controls.data_)) return kIOReturnIOError;
    return kIOReturnSuccess;
}

IOReturn Payload::discard() {
#ifdef ORCHARD_COLD_JOB
    address_=nullptr;
#endif
    IOReturn rc=kIOReturnSuccess;
    bzero(io,sizeof(io));
    if (command) {
        if (prepared) rc=command->complete();
        prepared=false;
        if (command->getMemoryDescriptor()) {
            const auto drop=command->clearMemoryDescriptor(false);
            if (rc==kIOReturnSuccess) rc=drop;
        }
        command->release();
        command=nullptr;
    }
    if (descriptor) { descriptor->release(); descriptor=nullptr; }
    return rc;
}
}
