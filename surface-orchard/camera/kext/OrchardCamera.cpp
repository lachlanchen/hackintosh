/*
 * OrchardCamera.kext: thin, root-only bridge to the Surface Book 2 camera
 * hardware (Intel IPU3 CIO2 + LPSS I2C + PCH GPIO). See OrchardCameraShared.h.
 *
 * Safety rules implemented here:
 *  - start() only records the provider. No register is touched until a root
 *    client opens the device.
 *  - One client at a time.
 *  - When the client closes or dies: disable every CSI-2 port, halt every
 *    enabled CIO2 DMA channel, clear PCI bus mastering, replay the client's
 *    teardown writes (sensor power-off), and only then release DMA memory.
 *    If the halt is not confirmed, the DMA memory is deliberately leaked.
 *  - PCI configuration writes cannot touch the header, BARs or ROM base.
 *  - DMA memory is zeroed before it is handed to the client.
 */
#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IODMACommand.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/pci/IOPCIDevice.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSNumber.h>

#include "OrchardCameraShared.h"
#include "OrchardFrontCCI.h"
#include "VoodooSerial/VoodooSerial/VoodooI2C/VoodooI2CDevice/VoodooI2CDeviceNub.hpp"

#define OCLog(fmt, ...) IOLog("OrchardCamera: " fmt "\n", ##__VA_ARGS__)

static constexpr uint64_t kPage = 4096;
static constexpr uint64_t kDMAPhysMask = 0x0000007FFFFFF000ULL; /* < 2^39, page aligned */

class OrchardCameraUserClient;

struct OCDMABuffer {
    IOBufferMemoryDescriptor *bmd;
    IODMACommand *cmd;
    uint64_t *seg;
    uint32_t segCount;
    uint64_t bytes;
};

class OrchardCamera : public IOService {
    OSDeclareDefaultStructors(OrchardCamera)

public:
    bool start(IOService *provider) override;
    void stop(IOService *provider) override;
    void free() override;

    IOReturn clientOpen(OrchardCameraUserClient *client);
    void clientClose(OrchardCameraUserClient *client);

    IOReturn regionInfo(uint32_t r, uint64_t *phys, uint64_t *len);
    IOReturn read32(uint32_t r, uint32_t off, uint32_t *val);
    IOReturn write32(uint32_t r, uint32_t off, uint32_t val);
    IOReturn configRead(uint32_t off, uint32_t width, uint32_t *val);
    IOReturn configWrite(uint32_t off, uint32_t width, uint32_t val);
    IOReturn setBusMaster(bool en, bool *was);
    IOReturn setMemEnable(bool en, bool *was);
    IOReturn allocDMA(uint64_t bytes, uint32_t *id, uint32_t *segs);
    IOReturn getDMASegment(uint32_t id, uint32_t idx, uint64_t *addr, uint64_t *len);
    IOReturn freeDMA(uint32_t id);
    IOReturn setTeardown(const OCTeardownEntry *e, uint32_t count);
    IOReturn stopCIO2(bool *halted);
    IOReturn frontCCI(const uint64_t *args, uint64_t *out);
    IOMemoryDescriptor *copyClientMemory(uint32_t type, IOOptionBits *options);

private:
    IOPCIDevice *fPCI;
    IOLock *fLock;
    OrchardCameraUserClient *fClient;
    bool fResolved;
    IOMemoryDescriptor *fRegion[kOCRegionCount];
    IOMemoryMap *fMap[kOCRegionCount];
    OCDMABuffer fDMA[kOCMaxDMABuffers];
    OCTeardownEntry fTeardown[kOCMaxTeardown];
    uint32_t fTeardownCount;

    void resolveRegionsLocked();
    VoodooI2CDeviceNub *fFront = nullptr;
    bool fVerifiedChip = false;
    volatile uint32_t *regionBase(uint32_t r, uint64_t *len) const;
    bool haltCIO2Locked();
    bool dmaQuiescentLocked();
    void releaseDMALocked(uint32_t id);
    void shutdownClientLocked(const char *why);
};

OSDefineMetaClassAndStructors(OrchardCamera, IOService)

class OrchardCameraUserClient : public IOUserClient {
    OSDeclareDefaultStructors(OrchardCameraUserClient)

public:
    bool initWithTask(task_t owningTask, void *securityID, UInt32 type, OSDictionary *properties) override;
    bool start(IOService *provider) override;
    IOReturn clientClose() override;
    IOReturn clientMemoryForType(UInt32 type, IOOptionBits *options, IOMemoryDescriptor **memory) override;
    IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments *args,
                            IOExternalMethodDispatch *dispatch, OSObject *target, void *reference) override;

    OrchardCamera *owner() const { return fOwner; }

private:
    OrchardCamera *fOwner;
    bool fOpen;
};

OSDefineMetaClassAndStructors(OrchardCameraUserClient, IOUserClient)

/* ------------------------------------------------------------------------ */

bool OrchardCamera::start(IOService *provider)
{
    if (!IOService::start(provider))
        return false;
    fPCI = OSDynamicCast(IOPCIDevice, provider);
    if (!fPCI)
        return false;
    fLock = IOLockAlloc();
    if (!fLock)
        return false;
    fClient = nullptr;
    fResolved = false;
    fTeardownCount = 0;
    for (uint32_t i = 0; i < kOCRegionCount; i++) {
        fRegion[i] = nullptr;
        fMap[i] = nullptr;
    }
    bzero(fDMA, sizeof(fDMA));
    setProperty("OrchardCameraInterfaceVersion", kOrchardCameraInterfaceVersion, 32);
    registerService();
    OCLog("attached to CIO2; idle until a root client opens it");
    return true;
}

void OrchardCamera::stop(IOService *provider)
{
    if (fLock) {
        IOLockLock(fLock);
        if (fClient)
            shutdownClientLocked("driver stop");
        IOLockUnlock(fLock);
    }
    IOService::stop(provider);
}

void OrchardCamera::free()
{
    OSSafeReleaseNULL(fFront);
    for (uint32_t i = 0; i < kOCRegionCount; i++) {
        OSSafeReleaseNULL(fMap[i]);
        OSSafeReleaseNULL(fRegion[i]);
    }
    if (fLock) {
        IOLockFree(fLock);
        fLock = nullptr;
    }
    IOService::free();
}

static VoodooI2CDeviceNub *copyFront()
{
    OSDictionary *match = IOService::serviceMatching("VoodooI2CDeviceNub");
    if (!match) return nullptr;
    OSIterator *it = IOService::getMatchingServices(match);
    match->release();
    if (!it) return nullptr;
    VoodooI2CDeviceNub *front = nullptr;
    while (OSObject *obj = it->getNextObject()) {
        auto nub = OSDynamicCast(VoodooI2CDeviceNub, obj);
        if (!nub || strcmp(nub->getName(), "CAMF")) continue;
        auto id = OSDynamicCast(OSData, nub->getProperty("compatible"));
        if (!id || !id->isEqualTo("INT33BE", sizeof("INT33BE"))) continue;
        IOService *p = nub->getProvider();
        while (p && !OSDynamicCast(IOPCIDevice,p)) p = p->getProvider();
        auto pci = OSDynamicCast(IOPCIDevice,p);
        if (!pci || pci->configRead32(kIOPCIConfigVendorID) != 0x9d628086) continue;
        if (front) { OSSafeReleaseNULL(front); break; }
        nub->retain(); front = nub;
    }
    it->release();
    return front;
}

IOReturn OrchardCamera::frontCCI(const uint64_t *a, uint64_t *out)
{
    *out = 0;
    IOLockLock(fLock);
    IOReturn rc = kIOReturnNotReady;
    if (!fClient || !fFront || fFront->isInactive()) goto done;
    if (a[0] == 2 && !a[1] && !a[2] && !a[3]) { rc = kIOReturnSuccess; goto done; }
    if (!oc_front_allowed(a[0],a[1],a[2],a[3])) { rc = kIOReturnBadArgument; goto done; }
    {
        UInt8 msg[5] = { static_cast<UInt8>(a[1]>>8), static_cast<UInt8>(a[1]) };
        if (a[0] == 0) {
            UInt8 id[2] = {};
            rc = fFront->writeReadI2C(msg,2,id,2);
            if (rc == kIOReturnSuccess) *out = (uint64_t(id[0])<<8) | id[1];
            fVerifiedChip = rc == kIOReturnSuccess && *out == 0x5690;
        } else if (fVerifiedChip) {
            for (unsigned i=0;i<a[2];++i) msg[2+i] = static_cast<UInt8>(a[3] >> (8*(a[2]-1-i)));
            rc = fFront->writeI2C(msg, static_cast<UInt16>(2+a[2]));
        }
    }
done:
    IOLockUnlock(fLock);
    return rc;
}

void OrchardCamera::resolveRegionsLocked()
{
    if (fResolved)
        return;

    IODeviceMemory *cio2 = fPCI->getDeviceMemoryWithRegister(kIOPCIConfigBaseAddress0);
    if (cio2 && cio2->getLength() >= 0x2000) {
        cio2->retain();
        fRegion[kOCRegionCIO2] = cio2;
    }
    // I2C2 and I2C3 belong to VoodooSerial. Never map their registers.

    OSDictionary *match = IOService::serviceMatching("VoodooGPIOSunrisePointLP");
    if (match) {
        IOService *controller = IOService::copyMatchingService(match);
        match->release();
        auto gpio = controller ? controller->getProvider() : nullptr;
        auto name = gpio ? OSDynamicCast(OSData, gpio->getProperty("name")) : nullptr;
        if (name && name->isEqualTo("INT344B",sizeof("INT344B"))) {
            const uint64_t expected[] = {0xfdaf0000,0xfdae0000,0xfdac0000};
            for (uint32_t i = 0; i < 3; i++) {
                IODeviceMemory *dm = gpio->getDeviceMemoryWithIndex(i);
                if (dm && dm->getLength() == 0x10000 && dm->getPhysicalAddress() == expected[i]) {
                    dm->retain();
                    fRegion[kOCRegionGPIOCom0 + i] = dm;
                }
            }
        }
        OSSafeReleaseNULL(controller);
    }

    for (uint32_t i = 0; i < kOCRegionCount; i++) {
        if (i == kOCRegionI2C2 || i == kOCRegionI2C3) continue;
        if (!fRegion[i]) {
            OCLog("region %u not found", i);
            continue;
        }
        fMap[i] = fRegion[i]->createMappingInTask(kernel_task, 0, kIOMapAnywhere | kIOMapInhibitCache);
        if (!fMap[i])
            OCLog("region %u could not be mapped", i);
    }
    fResolved = true;
}

volatile uint32_t *OrchardCamera::regionBase(uint32_t r, uint64_t *len) const
{
    if (r >= kOCRegionCount || !fMap[r])
        return nullptr;
    *len = fMap[r]->getLength();
    return reinterpret_cast<volatile uint32_t *>(fMap[r]->getVirtualAddress());
}

/*
 * Disable all CSI-2 receivers, halt all enabled DMA channels (2 s each at
 * most), abort open frames, then clear bus mastering so the device can no
 * longer write memory. Returns true only if every enabled channel reported
 * HALTED (or the device's MMIO was disabled, in which case clearing bus
 * mastering is what stops it).
 */
bool OrchardCamera::haltCIO2Locked()
{
    bool halted = true;
    uint64_t len = 0;
    volatile uint32_t *b = regionBase(kOCRegionCIO2, &len);
    uint16_t cmd = fPCI->configRead16(kIOPCIConfigCommand);

    if (b && len >= 0x2000 && (cmd & kIOPCICommandMemorySpace)) {
        for (uint32_t p = 0; p < OC_CIO2_NUM_PORTS; p++) {
            uint32_t base = OC_CIO2_PIPE_BASE(p);
            b[(base + OC_CIO2_IRQCTRL_MASK) / 4] = 0;
            b[(base + OC_CIO2_IRQCTRL_ENABLE) / 4] = 0;
            b[(base + OC_CIO2_CSIRX_ENABLE) / 4] = 0;
            b[(base + OC_CIO2_MIPIBE_ENABLE) / 4] = 0;
        }
        b[OC_CIO2_INT_EN / 4] = 0;
        for (uint32_t c = 0; c < OC_CIO2_NUM_DMA_CHAN; c++) {
            uint32_t v = b[OC_CIO2_CDMAC0(c) / 4];
            if (v == 0xFFFFFFFFu) {
                halted = false;
                continue;
            }
            if (!(v & OC_CIO2_CDMAC0_DMA_EN))
                continue;
            b[OC_CIO2_CDMAC0(c) / 4] = 0;
            bool ok = false;
            for (int i = 0; i < 500; i++) {
                v = b[OC_CIO2_CDMAC0(c) / 4];
                if (v & OC_CIO2_CDMAC0_DMA_HALTED) {
                    ok = true;
                    break;
                }
                IOSleep(4);
            }
            if (!ok) {
                OCLog("DMA channel %u did not report halted (CDMAC0=0x%08x)", c, v);
                halted = false;
            }
        }
        for (uint32_t p = 0; p < OC_CIO2_NUM_PORTS; p++) {
            b[OC_CIO2_PXM_FRF_CFG(p) / 4] = b[OC_CIO2_PXM_FRF_CFG(p) / 4] | OC_CIO2_PXM_FRF_CFG_ABORT;
            b[OC_CIO2_PBM_FOPN_ABORT / 4] = b[OC_CIO2_PBM_FOPN_ABORT / 4] | (1u << (8 * p));
        }
    }

    fPCI->setBusMasterEnable(false);
    (void)fPCI->configRead16(kIOPCIConfigCommand);
    IODelay(100);
    return halted;
}

/* True if the device cannot be writing memory right now. */
bool OrchardCamera::dmaQuiescentLocked()
{
    uint16_t cmd = fPCI->configRead16(kIOPCIConfigCommand);
    if (!(cmd & kIOPCICommandBusMaster))
        return true;
    uint64_t len = 0;
    volatile uint32_t *b = regionBase(kOCRegionCIO2, &len);
    if (!b || !(cmd & kIOPCICommandMemorySpace))
        return false;
    for (uint32_t c = 0; c < OC_CIO2_NUM_DMA_CHAN; c++) {
        uint32_t v = b[OC_CIO2_CDMAC0(c) / 4];
        if (v == 0xFFFFFFFFu || (v & OC_CIO2_CDMAC0_DMA_EN))
            return false;
    }
    return true;
}

void OrchardCamera::releaseDMALocked(uint32_t id)
{
    OCDMABuffer &d = fDMA[id];
    if (d.cmd) {
        d.cmd->clearMemoryDescriptor(true);
        d.cmd->release();
    }
    if (d.bmd)
        d.bmd->release();
    if (d.seg)
        IOFree(d.seg, sizeof(uint64_t) * d.segCount);
    bzero(&d, sizeof(d));
}

void OrchardCamera::shutdownClientLocked(const char *why)
{
    bool halted = haltCIO2Locked();

    for (uint32_t i = 0; i < fTeardownCount; i++) {
        const OCTeardownEntry &e = fTeardown[i];
        uint64_t len = 0;
        volatile uint32_t *b = regionBase(e.region, &len);
        if (b && !(e.offset & 3) && (uint64_t)e.offset + 4 <= len) {
            uint32_t v = b[e.offset / 4];
            b[e.offset / 4] = (v & ~e.mask) | (e.value & e.mask);
        }
        if (e.delayUs >= 1000)
            IOSleep(e.delayUs / 1000);
        else if (e.delayUs)
            IODelay(e.delayUs);
    }
    fTeardownCount = 0;

    uint32_t leaked = 0;
    for (uint32_t i = 0; i < kOCMaxDMABuffers; i++) {
        if (!fDMA[i].bmd)
            continue;
        if (halted) {
            releaseDMALocked(i);
        } else {
            /* Keep the memory wired forever rather than risk device writes into freed pages. */
            leaked++;
            bzero(&fDMA[i], sizeof(fDMA[i]));
        }
    }
    OCLog("client closed (%s): DMA %s, %u buffer(s) leaked", why, halted ? "halted" : "NOT confirmed halted", leaked);
    fClient = nullptr;
}

IOReturn OrchardCamera::clientOpen(OrchardCameraUserClient *client)
{
    IOLockLock(fLock);
    if (fClient) {
        IOLockUnlock(fLock);
        return kIOReturnExclusiveAccess;
    }
    resolveRegionsLocked();
    if (!fMap[kOCRegionCIO2]) {
        IOLockUnlock(fLock);
        return kIOReturnNoDevice;
    }
    /* CIO2's INTx line (IRQ 16) is shared and nobody services it: keep it masked. */
    uint16_t cmd = fPCI->configRead16(kIOPCIConfigCommand);
    fPCI->configWrite16(kIOPCIConfigCommand, cmd | 0x0400);
    fFront = copyFront();
    fVerifiedChip = false;
    fClient = client;
    IOLockUnlock(fLock);
    OCLog("root client opened");
    return kIOReturnSuccess;
}

void OrchardCamera::clientClose(OrchardCameraUserClient *client)
{
    IOLockLock(fLock);
    if (fClient == client) {
        shutdownClientLocked("close");
        OSSafeReleaseNULL(fFront);
    }
    IOLockUnlock(fLock);
}

IOReturn OrchardCamera::regionInfo(uint32_t r, uint64_t *phys, uint64_t *len)
{
    if (r >= kOCRegionCount)
        return kIOReturnBadArgument;
    if (!fRegion[r] || !fMap[r])
        return kIOReturnNotFound;
    IOByteCount segLen = 0;
    *phys = fRegion[r]->getPhysicalSegment(0, &segLen, kIOMemoryMapperNone);
    *len = fRegion[r]->getLength();
    return kIOReturnSuccess;
}

IOReturn OrchardCamera::read32(uint32_t r, uint32_t off, uint32_t *val)
{
    uint64_t len = 0;
    volatile uint32_t *b = regionBase(r, &len);
    if (!b)
        return kIOReturnNotFound;
    if ((off & 3) || (uint64_t)off + 4 > len)
        return kIOReturnBadArgument;
    *val = b[off / 4];
    return kIOReturnSuccess;
}

IOReturn OrchardCamera::write32(uint32_t r, uint32_t off, uint32_t val)
{
    uint64_t len = 0;
    volatile uint32_t *b = regionBase(r, &len);
    if (!b)
        return kIOReturnNotFound;
    if ((off & 3) || (uint64_t)off + 4 > len)
        return kIOReturnBadArgument;
    b[off / 4] = val;
    return kIOReturnSuccess;
}

IOReturn OrchardCamera::configRead(uint32_t off, uint32_t width, uint32_t *val)
{
    if (off >= 0x1000 || (width != 1 && width != 2 && width != 4) || (off & (width - 1)))
        return kIOReturnBadArgument;
    switch (width) {
    case 1: *val = fPCI->configRead8((UInt8)off); break;
    case 2: *val = fPCI->configRead16((UInt8)off); break;
    default:
        *val = off < 0x100 ? fPCI->configRead32((UInt8)off) : fPCI->extendedConfigRead32(off);
        break;
    }
    return kIOReturnSuccess;
}

IOReturn OrchardCamera::configWrite(uint32_t off, uint32_t width, uint32_t val)
{
    if (off >= 0x100 || (width != 1 && width != 2 && width != 4) || (off & (width - 1)))
        return kIOReturnBadArgument;
    uint32_t end = off + width;
    if (off < 0x04 || (off < 0x28 && end > 0x10) || (off < 0x34 && end > 0x30))
        return kIOReturnNotPermitted;
    switch (width) {
    case 1: fPCI->configWrite8((UInt8)off, (UInt8)val); break;
    case 2: fPCI->configWrite16((UInt8)off, (UInt16)val); break;
    default: fPCI->configWrite32((UInt8)off, val); break;
    }
    return kIOReturnSuccess;
}

IOReturn OrchardCamera::setBusMaster(bool en, bool *was)
{
    *was = fPCI->setBusMasterEnable(en);
    return kIOReturnSuccess;
}

IOReturn OrchardCamera::setMemEnable(bool en, bool *was)
{
    *was = fPCI->setMemoryEnable(en);
    return kIOReturnSuccess;
}

IOReturn OrchardCamera::allocDMA(uint64_t bytes, uint32_t *outId, uint32_t *outSegs)
{
    if (bytes == 0 || bytes > kOCMaxDMABytes)
        return kIOReturnBadArgument;
    bytes = (bytes + kPage - 1) & ~(kPage - 1);

    IOLockLock(fLock);
    uint32_t id = kOCMaxDMABuffers;
    for (uint32_t i = 0; i < kOCMaxDMABuffers; i++) {
        if (!fDMA[i].bmd) {
            id = i;
            break;
        }
    }
    if (id == kOCMaxDMABuffers) {
        IOLockUnlock(fLock);
        return kIOReturnNoResources;
    }

    OCDMABuffer d = {};
    IOReturn ret = kIOReturnNoMemory;
    d.bytes = bytes;
    d.segCount = (uint32_t)(bytes / kPage);
    d.bmd = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task,
        kIODirectionInOut | kIOMemoryKernelUserShared, bytes, kDMAPhysMask);
    if (!d.bmd)
        goto fail;
    bzero(d.bmd->getBytesNoCopy(), bytes);
    d.cmd = IODMACommand::withSpecification(kIODMACommandOutputHost64, 39, kPage,
                                            IODMACommand::kMapped, 0, 1);
    if (!d.cmd)
        goto fail;
    ret = d.cmd->setMemoryDescriptor(d.bmd, true);
    if (ret != kIOReturnSuccess)
        goto fail;
    d.seg = static_cast<uint64_t *>(IOMalloc(sizeof(uint64_t) * d.segCount));
    if (!d.seg) {
        ret = kIOReturnNoMemory;
        goto fail;
    }
    {
        UInt64 offset = 0;
        uint32_t n = 0;
        while (offset < bytes && n < d.segCount) {
            IODMACommand::Segment64 segs[32];
            UInt32 num = 32;
            ret = d.cmd->gen64IOVMSegments(&offset, segs, &num);
            if (ret != kIOReturnSuccess || num == 0) {
                ret = ret == kIOReturnSuccess ? kIOReturnInternalError : ret;
                goto fail;
            }
            for (UInt32 k = 0; k < num; k++) {
                uint64_t a = segs[k].fIOVMAddr, l = segs[k].fLength;
                if ((a & (kPage - 1)) || (l & (kPage - 1)) || l == 0 || a + l > (1ULL << 39)) {
                    ret = kIOReturnDMAError;
                    goto fail;
                }
                for (uint64_t p = 0; p < l && n < d.segCount; p += kPage)
                    d.seg[n++] = a + p;
            }
        }
        if (n != d.segCount) {
            ret = kIOReturnDMAError;
            goto fail;
        }
    }
    fDMA[id] = d;
    IOLockUnlock(fLock);
    *outId = id;
    *outSegs = d.segCount;
    return kIOReturnSuccess;

fail:
    fDMA[id] = d;
    releaseDMALocked(id);
    IOLockUnlock(fLock);
    OCLog("DMA allocation of %llu bytes failed: 0x%x", bytes, ret);
    return ret;
}

IOReturn OrchardCamera::getDMASegment(uint32_t id, uint32_t idx, uint64_t *addr, uint64_t *len)
{
    IOReturn ret = kIOReturnBadArgument;
    IOLockLock(fLock);
    if (id < kOCMaxDMABuffers && fDMA[id].bmd && idx < fDMA[id].segCount) {
        *addr = fDMA[id].seg[idx];
        *len = kPage;
        ret = kIOReturnSuccess;
    }
    IOLockUnlock(fLock);
    return ret;
}

IOReturn OrchardCamera::freeDMA(uint32_t id)
{
    IOReturn ret = kIOReturnBadArgument;
    IOLockLock(fLock);
    if (id < kOCMaxDMABuffers && fDMA[id].bmd) {
        if (!dmaQuiescentLocked()) {
            ret = kIOReturnBusy;
        } else {
            releaseDMALocked(id);
            ret = kIOReturnSuccess;
        }
    }
    IOLockUnlock(fLock);
    return ret;
}

IOReturn OrchardCamera::setTeardown(const OCTeardownEntry *e, uint32_t count)
{
    if (count > kOCMaxTeardown)
        return kIOReturnBadArgument;
    for (uint32_t i = 0; i < count; i++) {
        if (e[i].region >= kOCRegionCount || (e[i].offset & 3) || e[i].delayUs > 100000)
            return kIOReturnBadArgument;
    }
    IOLockLock(fLock);
    if (count)
        bcopy(e, fTeardown, sizeof(OCTeardownEntry) * count);
    fTeardownCount = count;
    IOLockUnlock(fLock);
    return kIOReturnSuccess;
}

IOReturn OrchardCamera::stopCIO2(bool *halted)
{
    IOLockLock(fLock);
    *halted = haltCIO2Locked();
    IOLockUnlock(fLock);
    return kIOReturnSuccess;
}

IOMemoryDescriptor *OrchardCamera::copyClientMemory(uint32_t type, IOOptionBits *options)
{
    IOMemoryDescriptor *md = nullptr;
    IOLockLock(fLock);
    if (type < kOCRegionCount) {
        md = fMap[type] ? fRegion[type] : nullptr;
        *options |= kIOMapInhibitCache;
    } else if (type >= kOCDMAMemoryTypeBase && type < kOCDMAMemoryTypeBase + kOCMaxDMABuffers) {
        md = fDMA[type - kOCDMAMemoryTypeBase].bmd;
    }
    if (md)
        md->retain();
    IOLockUnlock(fLock);
    return md;
}

/* ------------------------------------------------------------------------ */

bool OrchardCameraUserClient::initWithTask(task_t owningTask, void *securityID, UInt32 type, OSDictionary *properties)
{
    if (clientHasPrivilege(securityID, kIOClientPrivilegeAdministrator) != kIOReturnSuccess)
        return false;
    fOwner = nullptr;
    fOpen = false;
    return IOUserClient::initWithTask(owningTask, securityID, type, properties);
}

bool OrchardCameraUserClient::start(IOService *provider)
{
    fOwner = OSDynamicCast(OrchardCamera, provider);
    if (!fOwner || !IOUserClient::start(provider))
        return false;
    if (fOwner->clientOpen(this) != kIOReturnSuccess)
        return false;
    fOpen = true;
    return true;
}

IOReturn OrchardCameraUserClient::clientClose()
{
    if (fOpen && fOwner) {
        fOwner->clientClose(this);
        fOpen = false;
    }
    terminate();
    return kIOReturnSuccess;
}

IOReturn OrchardCameraUserClient::clientMemoryForType(UInt32 type, IOOptionBits *options, IOMemoryDescriptor **memory)
{
    if (!fOpen || !fOwner)
        return kIOReturnNotOpen;
    IOMemoryDescriptor *md = fOwner->copyClientMemory(type, options);
    if (!md)
        return kIOReturnNotFound;
    *memory = md;
    return kIOReturnSuccess;
}

#define UC(t) (static_cast<OrchardCameraUserClient *>(t)->owner())

static IOReturn mGetInfo(OSObject *, void *, IOExternalMethodArguments *a)
{
    a->scalarOutput[0] = kOrchardCameraInterfaceVersion;
    a->scalarOutput[1] = kOCMaxDMABuffers;
    a->scalarOutput[2] = kOCMaxTeardown;
    return kIOReturnSuccess;
}

static IOReturn mRegionInfo(OSObject *t, void *, IOExternalMethodArguments *a)
{
    uint64_t phys = 0, len = 0;
    IOReturn r = UC(t)->regionInfo((uint32_t)a->scalarInput[0], &phys, &len);
    a->scalarOutput[0] = phys;
    a->scalarOutput[1] = len;
    return r;
}

static IOReturn mRead32(OSObject *t, void *, IOExternalMethodArguments *a)
{
    uint32_t v = 0;
    IOReturn r = UC(t)->read32((uint32_t)a->scalarInput[0], (uint32_t)a->scalarInput[1], &v);
    a->scalarOutput[0] = v;
    return r;
}

static IOReturn mWrite32(OSObject *t, void *, IOExternalMethodArguments *a)
{
    return UC(t)->write32((uint32_t)a->scalarInput[0], (uint32_t)a->scalarInput[1], (uint32_t)a->scalarInput[2]);
}

static IOReturn mConfigRead(OSObject *t, void *, IOExternalMethodArguments *a)
{
    uint32_t v = 0;
    IOReturn r = UC(t)->configRead((uint32_t)a->scalarInput[0], (uint32_t)a->scalarInput[1], &v);
    a->scalarOutput[0] = v;
    return r;
}

static IOReturn mConfigWrite(OSObject *t, void *, IOExternalMethodArguments *a)
{
    return UC(t)->configWrite((uint32_t)a->scalarInput[0], (uint32_t)a->scalarInput[1], (uint32_t)a->scalarInput[2]);
}

static IOReturn mSetBusMaster(OSObject *t, void *, IOExternalMethodArguments *a)
{
    bool was = false;
    IOReturn r = UC(t)->setBusMaster(a->scalarInput[0] != 0, &was);
    a->scalarOutput[0] = was;
    return r;
}

static IOReturn mSetMemEnable(OSObject *t, void *, IOExternalMethodArguments *a)
{
    bool was = false;
    IOReturn r = UC(t)->setMemEnable(a->scalarInput[0] != 0, &was);
    a->scalarOutput[0] = was;
    return r;
}

static IOReturn mAllocDMA(OSObject *t, void *, IOExternalMethodArguments *a)
{
    uint32_t id = 0, segs = 0;
    IOReturn r = UC(t)->allocDMA(a->scalarInput[0], &id, &segs);
    a->scalarOutput[0] = id;
    a->scalarOutput[1] = segs;
    return r;
}

static IOReturn mGetDMASegment(OSObject *t, void *, IOExternalMethodArguments *a)
{
    uint64_t addr = 0, len = 0;
    IOReturn r = UC(t)->getDMASegment((uint32_t)a->scalarInput[0], (uint32_t)a->scalarInput[1], &addr, &len);
    a->scalarOutput[0] = addr;
    a->scalarOutput[1] = len;
    return r;
}

static IOReturn mFreeDMA(OSObject *t, void *, IOExternalMethodArguments *a)
{
    return UC(t)->freeDMA((uint32_t)a->scalarInput[0]);
}

static IOReturn mSetTeardown(OSObject *t, void *, IOExternalMethodArguments *a)
{
    if (a->structureInputSize % sizeof(OCTeardownEntry))
        return kIOReturnBadArgument;
    uint32_t count = (uint32_t)(a->structureInputSize / sizeof(OCTeardownEntry));
    return UC(t)->setTeardown(static_cast<const OCTeardownEntry *>(a->structureInput), count);
}

static IOReturn mStopCIO2(OSObject *t, void *, IOExternalMethodArguments *a)
{
    bool halted = false;
    IOReturn r = UC(t)->stopCIO2(&halted);
    a->scalarOutput[0] = halted;
    return r;
}

static const IOExternalMethodDispatch sMethods[kOCMethodCount] = {
    { mGetInfo, 0, 0, 3, 0 },
    { mRegionInfo, 1, 0, 2, 0 },
    { mRead32, 2, 0, 1, 0 },
    { mWrite32, 3, 0, 0, 0 },
    { mConfigRead, 2, 0, 1, 0 },
    { mConfigWrite, 3, 0, 0, 0 },
    { mSetBusMaster, 1, 0, 1, 0 },
    { mSetMemEnable, 1, 0, 1, 0 },
    { mAllocDMA, 1, 0, 2, 0 },
    { mGetDMASegment, 2, 0, 2, 0 },
    { mFreeDMA, 1, 0, 0, 0 },
    { mSetTeardown, 0, kIOUCVariableStructureSize, 0, 0 },
    { mStopCIO2, 0, 0, 1, 0 },
    { [](OSObject *t, void *, IOExternalMethodArguments *a) {
        return UC(t)->frontCCI(a->scalarInput, a->scalarOutput);
    }, 4, 0, 1, 0 },
};

IOReturn OrchardCameraUserClient::externalMethod(uint32_t selector, IOExternalMethodArguments *args,
                                                 IOExternalMethodDispatch *, OSObject *, void *)
{
    if (!fOpen || !fOwner)
        return kIOReturnNotOpen;
    if (selector >= kOCMethodCount)
        return kIOReturnUnsupported;
    return IOUserClient::externalMethod(selector, args,
                                        const_cast<IOExternalMethodDispatch *>(&sMethods[selector]), this, nullptr);
}
