// Private buffers only: the sensor trial publishes neither mappings nor DMA addresses.
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IODMACommand.h>
#include <IOKit/IOMapper.h>
#include <IOKit/IOLib.h>
#include <IOKit/pci/IOPCIDevice.h>
#include <kern/clock.h>
extern "C" {
#include "oc_hw.h"
}

#ifndef ORCHARD_MAPPED_VIDEO
static IOPCIDevice *pci(oc_dev *d) { return static_cast<IOPCIDevice *>(d->pci); }
int oc_bus_master(oc_dev *d, bool enabled)
{
    if (enabled) d->master = true; // Track the attempt even if readback fails.
    pci(d)->setBusMasterEnable(enabled);
    auto cmd = pci(d)->configRead16(kIOPCIConfigCommand);
    return cmd == 0xffff || bool(cmd & kIOPCICommandBusMaster) != enabled ? -1 : 0;
}
#endif

uint64_t oc_now_us(void)
{
    uint64_t abstime, ns;
    clock_get_uptime(&abstime);
    absolutetime_to_nanoseconds(abstime, &ns);
    return ns / 1000;
}
void oc_sleep_us(uint64_t us) { if (us >= 1000) IOSleep((unsigned)(us/1000)); else IODelay((unsigned)us); }

int oc_stop_cio2(oc_dev *d, bool *halted)
{
    const uint32_t state = oc_rd(d, kOCRegionCIO2, OC_CIO2_CDMAC0(0));
    *halted = state != UINT32_MAX && !(state & OC_CIO2_CDMAC0_DMA_EN) &&
              (state & OC_CIO2_CDMAC0_DMA_HALTED);
    if (oc_bus_master(d,false)) *halted = false;
    if (!*halted) d->quarantine = true;
    d->master = false;
    return *halted ? 0 : -1;
}

#ifndef ORCHARD_MAPPED_VIDEO
int oc_dma_free(oc_dev *d, oc_dma *b)
{
    if (d->quarantine || d->master) return -1;
    auto command = static_cast<IODMACommand *>(b->command);
    if (command) {
        if (command->getMemoryDescriptor()) command->clearMemoryDescriptor();
        command->release();
    }
#ifdef ORCHARD_SCENE_FRAME
    if (b->va) bzero(b->va,b->bytes);
#endif
    if (b->memory) static_cast<IOBufferMemoryDescriptor *>(b->memory)->release();
    if (b->pa) IOFree(b->pa, b->pages * sizeof(*b->pa));
    bzero(b,sizeof(*b));
    return 0;
}

int oc_dma_alloc(oc_dev *d, size_t bytes, oc_dma *b)
{
    if (d->master || d->quarantine || !bytes || bytes > 2*1024*1024) return -1;
    size_t size = (bytes + 4095) & ~size_t(4095);
    b->pages = static_cast<uint32_t>(size / 4096);
    // Keep even a mapper-less allocation inside CIO2's 39-bit address range.
    auto mem = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task,kIODirectionInOut,size,(1ULL<<39)-4096);
    if (!mem) return -1;
    b->memory = mem; b->bytes = bytes;
    b->va = static_cast<uint8_t *>(mem->getBytesNoCopy());
    auto mapper = IOMapper::copyMapperForDevice(pci(d));
    auto command = IODMACommand::withSpecification(kIODMACommandOutputHost64,39,4096,
                                      IODMACommand::kMapped,0,4096,mapper);
    if (mapper) mapper->release();
    b->command = command;
    b->pa = static_cast<uint64_t *>(IOMalloc(b->pages * sizeof(*b->pa)));
    if (!b->va || !command || !b->pa || command->setMemoryDescriptor(mem) != kIOReturnSuccess)
        goto fail;
    bzero(b->va,size);
    for (uint32_t i=0;i<b->pages;++i) {
        UInt64 offset = UInt64(i)*4096;
        UInt32 n = 1;
        IODMACommand::Segment64 s{};
        if (command->gen64IOVMSegments(&offset,&s,&n) != kIOReturnSuccess || n != 1 ||
            s.fLength != 4096 || !s.fIOVMAddr || (s.fIOVMAddr & 4095) ||
            s.fIOVMAddr >= (1ULL<<39) || offset != UInt64(i+1)*4096) goto fail;
        b->pa[i] = s.fIOVMAddr;
    }
    b->valid = true;
    return 0;
fail:
    oc_dma_free(d,b);
    return -1;
}
#endif
