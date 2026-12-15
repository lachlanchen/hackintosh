// SPDX-License-Identifier: MIT
#include "RadioMapper.hpp"
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IODMACommand.h>
#include <IOKit/IOMapper.h>
#include <IOKit/pci/IOPCIDevice.h>
#include <mach/task.h>

namespace orchard::radio {
namespace {
struct Owner {
    IOPCIDevice &device;
    IOService &client;
    IOMapper &mapper;
    const uint64_t &generation;
    IOBufferMemoryDescriptor *buffer=nullptr;
    IODMACommand *dma=nullptr;
    bool prepared=false;

    Binding binding() const {
        const uint64_t epoch=__atomic_load_n(&generation,__ATOMIC_ACQUIRE);
        if (!epoch || client.isInactive() || device.isInactive() ||
            client.getProvider()!=&device || !device.isOpen(&client) ||
            client.getProperty("IOPCIUseDeviceMapper")!=kOSBooleanTrue ||
            device.getBusNumber()!=1 || device.getDeviceNumber() || device.getFunctionNumber() ||
            device.configRead32(kIOPCIConfigVendorID)!=0x2b3811ab ||
            device.configRead32(kIOPCIConfigSubSystemVendorID)!=0x045e0007 ||
            device.configRead32(kIOPCIConfigRevisionID)!=0x02000000) return {};
        UInt8 pm=0;
        if (!device.findPCICapability(kIOPCIPowerManagementCapability,&pm) ||
            pm<0x40 || pm>0xf8 || (pm&3) || device.configRead8(pm)!=kIOPCIPowerManagementCapability ||
            (device.configRead16(pm+4)&3)) return {};
        const UInt16 command=device.configRead16(kIOPCIConfigCommand);
        OSObject *parent=device.copyProperty("iommu-parent");
        const bool same=parent==&mapper;
        OSSafeReleaseNULL(parent);
        if (!same || mapper.isInactive() || mapper.getPageSize()!=pageBytes ||
            __atomic_load_n(&generation,__ATOMIC_ACQUIRE)!=epoch) return {};
        return {device.getRegistryEntryID(),mapper.getRegistryEntryID(),epoch,
                reinterpret_cast<uintptr_t>(IOMapper::gSystem),
                reinterpret_cast<uintptr_t>(&mapper),command};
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
    if (mapper && mapper!=IOMapper::gSystem && mapper->metaCast("AppleVTDDeviceMapper") &&
        epoch==__atomic_load_n(&generation,__ATOMIC_ACQUIRE)) {
        Owner owner{device,client,*mapper,generation};
        result=exercise(owner);
    }
    OSSafeReleaseNULL(parent);
    if (result==Result::passed && epoch!=__atomic_load_n(&generation,__ATOMIC_ACQUIRE))
        return Result::changed;
    return result;
}
}
