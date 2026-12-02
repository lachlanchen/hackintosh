#include "oc_hw.h"
#include <CoreFoundation/CFNumber.h>

#include <mach/mach.h>
#include <mach/mach_time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

uint64_t oc_now_us(void)
{
    return clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1000;
}

void oc_sleep_us(uint64_t us)
{
    struct timespec ts = { (time_t)(us / 1000000), (long)((us % 1000000) * 1000) };
    while (nanosleep(&ts, &ts) != 0) {
    }
}

int oc_open(oc_dev *d)
{
    memset(d, 0, sizeof(*d));
    io_service_t svc = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching(kOrchardCameraClassName));
    if (!svc) {
        fprintf(stderr, "orchard-cam: OrchardCamera driver is not loaded\n");
        return -1;
    }
    CFTypeRef abi = IORegistryEntryCreateCFProperty(svc, CFSTR("OrchardCameraInterfaceVersion"), kCFAllocatorDefault, 0);
    int version = 0;
    bool compatible = abi && CFGetTypeID(abi) == CFNumberGetTypeID() &&
        CFNumberGetValue((CFNumberRef)abi, kCFNumberIntType, &version) && version == kOrchardCameraInterfaceVersion;
    if (abi) CFRelease(abi);
    if (!compatible) {
        IOObjectRelease(svc);
        fprintf(stderr, "orchard-cam: loaded bridge ABI %d, need %u; hardware not opened\n",
                version, kOrchardCameraInterfaceVersion);
        return -1;
    }
    kern_return_t kr = IOServiceOpen(svc, mach_task_self(), 0, &d->conn);
    IOObjectRelease(svc);
    if (kr != KERN_SUCCESS) {
        fprintf(stderr, "orchard-cam: cannot open driver (0x%x)%s\n", kr,
                geteuid() ? "; run as root" : "; another client may hold it");
        return -1;
    }
    uint64_t out[3];
    uint32_t outN = 3;
    kr = IOConnectCallScalarMethod(d->conn, kOCMethodGetInfo, NULL, 0, out, &outN);
    if (kr != KERN_SUCCESS || out[0] != kOrchardCameraInterfaceVersion) {
        fprintf(stderr, "orchard-cam: driver interface mismatch (kr 0x%x, version %llu)\n", kr, out[0]);
        oc_close(d);
        return -1;
    }
    for (unsigned r = 0; r < kOCRegionCount; r++) {
        uint64_t in = r, o[2];
        uint32_t n = 2;
        if (IOConnectCallScalarMethod(d->conn, kOCMethodRegionInfo, &in, 1, o, &n) != KERN_SUCCESS)
            continue;
        mach_vm_address_t addr = 0;
        mach_vm_size_t size = 0;
        kr = IOConnectMapMemory64(d->conn, r, mach_task_self(), &addr, &size, kIOMapAnywhere | kIOMapInhibitCache);
        if (kr != KERN_SUCCESS) {
            fprintf(stderr, "orchard-cam: map region %u failed (0x%x)\n", r, kr);
            continue;
        }
        d->reg[r] = (volatile uint32_t *)(uintptr_t)addr;
        d->regLen[r] = size;
        d->regPhys[r] = o[0];
    }
    if (!d->reg[kOCRegionCIO2]) {
        fprintf(stderr, "orchard-cam: CIO2 registers unavailable\n");
        oc_close(d);
        return -1;
    }
    return 0;
}

void oc_close(oc_dev *d)
{
    if (!d->conn)
        return;
    for (unsigned r = 0; r < kOCRegionCount; r++) {
        if (d->reg[r])
            IOConnectUnmapMemory64(d->conn, r, mach_task_self(), (mach_vm_address_t)(uintptr_t)d->reg[r]);
        d->reg[r] = NULL;
    }
    IOServiceClose(d->conn);
    d->conn = 0;
}

int oc_cfg_read(oc_dev *d, uint32_t off, uint32_t width, uint32_t *val)
{
    uint64_t in[2] = { off, width }, out = 0;
    uint32_t n = 1;
    kern_return_t kr = IOConnectCallScalarMethod(d->conn, kOCMethodConfigRead, in, 2, &out, &n);
    *val = (uint32_t)out;
    return kr == KERN_SUCCESS ? 0 : -1;
}

int oc_cfg_write(oc_dev *d, uint32_t off, uint32_t width, uint32_t val)
{
    uint64_t in[3] = { off, width, val };
    return IOConnectCallScalarMethod(d->conn, kOCMethodConfigWrite, in, 3, NULL, NULL) == KERN_SUCCESS ? 0 : -1;
}

int oc_bus_master(oc_dev *d, bool en)
{
    uint64_t in = en, out = 0;
    uint32_t n = 1;
    return IOConnectCallScalarMethod(d->conn, kOCMethodSetBusMaster, &in, 1, &out, &n) == KERN_SUCCESS ? 0 : -1;
}

int oc_mem_enable(oc_dev *d, bool en)
{
    uint64_t in = en, out = 0;
    uint32_t n = 1;
    return IOConnectCallScalarMethod(d->conn, kOCMethodSetMemEnable, &in, 1, &out, &n) == KERN_SUCCESS ? 0 : -1;
}

int oc_dma_alloc(oc_dev *d, size_t bytes, oc_dma *b)
{
    memset(b, 0, sizeof(*b));
    uint64_t in = bytes, out[2];
    uint32_t n = 2;
    kern_return_t kr = IOConnectCallScalarMethod(d->conn, kOCMethodAllocDMA, &in, 1, out, &n);
    if (kr != KERN_SUCCESS) {
        fprintf(stderr, "orchard-cam: DMA alloc of %zu bytes failed (0x%x)\n", bytes, kr);
        return -1;
    }
    b->id = (uint32_t)out[0];
    b->pages = (uint32_t)out[1];
    b->bytes = (size_t)b->pages * 4096;
    b->pa = calloc(b->pages, sizeof(uint64_t));
    if (!b->pa)
        goto fail;
    for (uint32_t i = 0; i < b->pages; i++) {
        uint64_t a[2] = { b->id, i }, o[2];
        uint32_t m = 2;
        if (IOConnectCallScalarMethod(d->conn, kOCMethodGetDMASegment, a, 2, o, &m) != KERN_SUCCESS)
            goto fail;
        if ((o[0] & 0xfff) || o[1] != 4096 || o[0] >= (1ull << 39))
            goto fail;
        b->pa[i] = o[0];
    }
    mach_vm_address_t addr = 0;
    mach_vm_size_t size = 0;
    kr = IOConnectMapMemory64(d->conn, kOCDMAMemoryTypeBase + b->id, mach_task_self(), &addr, &size, kIOMapAnywhere);
    if (kr != KERN_SUCCESS || size < b->bytes)
        goto fail;
    b->va = (uint8_t *)(uintptr_t)addr;
    b->valid = true;
    return 0;
fail:
    fprintf(stderr, "orchard-cam: DMA buffer %u setup failed\n", b->id);
    free(b->pa);
    b->pa = NULL;
    uint64_t id = b->id;
    IOConnectCallScalarMethod(d->conn, kOCMethodFreeDMA, &id, 1, NULL, NULL);
    return -1;
}

int oc_dma_free(oc_dev *d, oc_dma *b)
{
    if (!b->valid)
        return 0;
    IOConnectUnmapMemory64(d->conn, kOCDMAMemoryTypeBase + b->id, mach_task_self(), (mach_vm_address_t)(uintptr_t)b->va);
    uint64_t id = b->id;
    kern_return_t kr = IOConnectCallScalarMethod(d->conn, kOCMethodFreeDMA, &id, 1, NULL, NULL);
    free(b->pa);
    memset(b, 0, sizeof(*b));
    return kr == KERN_SUCCESS ? 0 : -1;
}

int oc_set_teardown(oc_dev *d, const OCTeardownEntry *e, uint32_t n)
{
    return IOConnectCallStructMethod(d->conn, kOCMethodSetTeardown, e, sizeof(*e) * n, NULL, NULL) == KERN_SUCCESS ? 0 : -1;
}

int oc_stop_cio2(oc_dev *d, bool *halted)
{
    uint64_t out = 0;
    uint32_t n = 1;
    kern_return_t kr = IOConnectCallScalarMethod(d->conn, kOCMethodStopCIO2, NULL, 0, &out, &n);
    *halted = out != 0;
    return kr == KERN_SUCCESS ? 0 : -1;
}
