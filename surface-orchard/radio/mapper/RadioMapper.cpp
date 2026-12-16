// SPDX-License-Identifier: MIT
#include "RadioMapper.hpp"
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IODMACommand.h>
#include <IOKit/IOMapper.h>
#include <IOKit/pci/IOPCIDevice.h>
#include <mach/task.h>

namespace orchard::radio {
namespace {
uintptr_t systemMapper() {
    return reinterpret_cast<uintptr_t>(__atomic_load_n(&IOMapper::gSystem,__ATOMIC_ACQUIRE));
}

struct Configuration {
    uint64_t endpoint,epoch;
    uintptr_t system;
    uint16_t command;
    uint8_t capability;

    bool valid() const {
        return endpoint && epoch && system && !(system&7u) && !(command&~0x402u) && capability;
    }
    bool same(Configuration b) const {
        return valid() && endpoint==b.endpoint && epoch==b.epoch && system==b.system &&
               command==b.command && capability==b.capability;
    }
};

Configuration inspect(IOPCIDevice &device,IOService &client,const uint64_t &generation) {
    const uint64_t epoch=__atomic_load_n(&generation,__ATOMIC_ACQUIRE);
    const uintptr_t system=systemMapper();
    if (!epoch || !system || (system&7u) || client.isInactive() || device.isInactive() ||
        client.getProvider()!=&device || client.getProperty("IOPCIUseDeviceMapper")!=kOSBooleanTrue ||
        device.getBusNumber()!=1 || device.getDeviceNumber() || device.getFunctionNumber() ||
        device.configRead32(kIOPCIConfigVendorID)!=0x2b3811ab ||
        device.configRead32(kIOPCIConfigSubSystemVendorID)!=0x045e0007 ||
        device.configRead32(kIOPCIConfigRevisionID)!=0x02000000) return {};
    UInt8 pm=0;
    if (!device.findPCICapability(kIOPCIPowerManagementCapability,&pm) ||
        pm<0x40 || pm>0xf8 || (pm&3) || device.configRead8(pm)!=kIOPCIPowerManagementCapability ||
        (device.configRead16(pm+4)&3)) return {};
    const UInt16 command=device.configRead16(kIOPCIConfigCommand);
    const auto endpoint=device.getRegistryEntryID();
    if (device.isInactive() || client.isInactive() || client.getProvider()!=&device ||
        system!=systemMapper() || __atomic_load_n(&generation,__ATOMIC_ACQUIRE)!=epoch) return {};
    return {endpoint,epoch,system,command,pm};
}

struct Owner {
    IOPCIDevice &device;
    IOService &client;
    IOMapper &mapper;
    const uint64_t &generation;
    IOBufferMemoryDescriptor *buffer=nullptr;
    IODMACommand *dma=nullptr;
    bool prepared=false;

    Binding binding() const {
        if (!device.isOpen(&client)) return {};
        const auto state=inspect(device,client,generation);
        if (!state.valid()) return {};
        OSObject *parent=device.copyProperty("iommu-parent");
        const bool same=parent==&mapper;
        OSSafeReleaseNULL(parent);
        if (!same || mapper.isInactive() || mapper.getPageSize()!=pageBytes ||
            !device.isOpen(&client) || state.system!=systemMapper() ||
            __atomic_load_n(&generation,__ATOMIC_ACQUIRE)!=state.epoch) return {};
        return {state.endpoint,mapper.getRegistryEntryID(),state.epoch,state.system,
                reinterpret_cast<uintptr_t>(&mapper),state.command
#ifdef ORCHARD_DOMAIN_LEASE
                ,&mapper // qualify() still owns the original copyProperty retain
#endif
        };
    }
    uint8_t *allocate() {
        buffer=IOBufferMemoryDescriptor::inTaskWithOptions(kernel_task,kIODirectionOut,
                                                           stagingBytes,pageBytes);
        if (!buffer || buffer->getLength()!=stagingBytes) return nullptr;
        return static_cast<uint8_t *>(buffer->getBytesNoCopy());
    }
    bool prepare() {
        dma=IODMACommand::withSpecification(kIODMACommandOutputHost64,32,stagingBytes,
            IODMACommand::kMapped,pageBytes,blockBytes,&mapper);
        prepared=dma && dma->setMemoryDescriptor(buffer,true)==kIOReturnSuccess;
        return prepared;
    }
    Segment range() const {
        UInt64 offset=0;
        UInt32 count=1;
        IODMACommand::Segment64 segment{};
        if (!prepared || dma->getMemoryDescriptor()!=buffer ||
            dma->gen64IOVMSegments(&offset,&segment,&count)!=kIOReturnSuccess) return {};
        return {segment.fIOVMAddr,segment.fLength,offset,count};
    }
    bool outbound() {
        return prepared && dma->synchronize(kIODirectionOut)==kIOReturnSuccess;
    }
    bool release() {
        // Check unmap independently: auto-complete via clear can hide its status.
        bool ok=true;
        if (dma) {
            if (prepared) ok=dma->complete()==kIOReturnSuccess;
            prepared=false;
            if (dma->getMemoryDescriptor() && dma->clearMemoryDescriptor(false)!=kIOReturnSuccess)
                ok=false;
            OSSafeReleaseNULL(dma);
        }
        OSSafeReleaseNULL(buffer);
        return ok;
    }
};
}

Result qualify(IOPCIDevice &device,IOService &client,const uint64_t &generation) {
    // Never wait for an unresolved registry reference or use the system
    // domain. Keep one strong reference through release and the final check.
    const uint64_t epoch=__atomic_load_n(&generation,__ATOMIC_ACQUIRE);
    if (!epoch || client.isInactive() || client.getProvider()!=&device ||
        device.isInactive() || !device.isOpen(&client)) return Result::refused;
    OSObject *parent=device.copyProperty("iommu-parent");
    auto mapper=OSDynamicCast(IOMapper,parent);
    Result result=Result::refused;
    if (mapper && reinterpret_cast<uintptr_t>(mapper)!=systemMapper() &&
        mapper->metaCast("AppleVTDDeviceMapper") &&
        epoch==__atomic_load_n(&generation,__ATOMIC_ACQUIRE)) {
        Owner owner{device,client,*mapper,generation};
        result=exercise(owner);
    }
    OSSafeReleaseNULL(parent);
    if (result==Result::passed && epoch!=__atomic_load_n(&generation,__ATOMIC_ACQUIRE))
        return Result::changed;
    return result;
}

Result qualifyClosed(IOPCIDevice &device,IOService &client,const uint64_t &generation) {
    if (device.isOpen()) return Result::busy;
    const Configuration initial=inspect(device,client,generation);
    if (!initial.valid()) return Result::refused;
    // Do not inherit a domain left by another driver. handleOpen must
    // select one for this client, not fall back to the system mapper.
    OSObject *prior=device.copyProperty("iommu-parent");
    if (prior) {
        prior->release();
        return Result::mapper;
    }
    if (device.isOpen() || !initial.same(inspect(device,client,generation)))
        return Result::changed;
    if (!device.open(&client)) return Result::open;
    Result result=Result::changed;
    if (device.isOpen(&client) && initial.same(inspect(device,client,generation))) {
        result=qualify(device,client,generation);
        if (!device.isOpen(&client) || !initial.same(inspect(device,client,generation)))
            result=Result::changed;
    }
    // A terminated client can lose the open. Never close the successor.
    if (!device.isOpen(&client)) return Result::close;
    device.close(&client);
    if (device.isOpen() || !initial.same(inspect(device,client,generation)) || device.isOpen())
        return Result::close;
    return result;
}
}
