// This executable substitutes records at link time. It must never supply the
// registry reader in the shipping library.
#include <assert.h>
#include <nvml.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include "SurfacePCI.h"

static const SurfacePCI present = {
    .bridge = 11, .gpu = 12, .status = {0x1043, 0x1043}, .capability = {0x43, 0x103},
};
static SurfacePCI samples[2];
static unsigned next;
static bool readable;

bool readSurfacePCI(SurfacePCI *out)
{
    *out = samples[next++ & 1];
    return readable;
}

static void feed(SurfacePCI value)
{
    samples[0] = samples[1] = value;
    next = 0;
    readable = true;
}

#define OK(x) assert((x) == NVML_SUCCESS)
#define BAD(x) assert((x) == NVML_ERROR_INVALID_ARGUMENT)
#define LOST(x) assert((x) == NVML_ERROR_GPU_IS_LOST)

static void reject(void)
{
    assert(nvmlInitWithFlags(NVML_INIT_FLAG_NO_GPUS) == NVML_ERROR_UNKNOWN);
    assert(nvmlShutdown() == NVML_ERROR_UNINITIALIZED);
    feed(present);
}

static void *concurrent(void *arg)
{
    for (int i = 0; i < 300; ++i) {
        unsigned value;
        nvmlDevice_t device;
        OK(nvmlInit());
        OK(nvmlDeviceGetCount(&value));
        assert(value == 1);
        OK(nvmlDeviceGetHandleByIndex(0, &device));
        assert(device == arg);
        OK(nvmlDeviceGetCurrPcieLinkWidth(device, &value));
        assert(value == 4);
        OK(nvmlShutdown());
    }
    return NULL;
}

int main(void)
{
    nvmlDevice_t d, alias;
    unsigned n = 7;
    char name[64];
    nvmlPciInfo_t pci;
    assert(nvmlDeviceGetCount(&n) == NVML_ERROR_UNINITIALIZED && n == 7);
    BAD(nvmlInitWithFlags(NVML_INIT_FLAG_FORCE_INIT));
    reject(); // unreadable
    feed((SurfacePCI){0});
    reject();
    feed((SurfacePCI){.bridge = 11});
    assert(nvmlInit() == NVML_ERROR_DRIVER_NOT_LOADED);
    OK(nvmlInitWithFlags(NVML_INIT_FLAG_NO_GPUS));
    assert(nvmlInit() == NVML_ERROR_DRIVER_NOT_LOADED);
    OK(nvmlDeviceGetCount(&n));
    assert(n == 0);
    BAD(nvmlDeviceGetHandleByIndex(0, &d));
    assert(nvmlDeviceGetHandleByPciBusId("0000:02:00.0", &d) == NVML_ERROR_NOT_FOUND);
    feed(present);
    LOST(nvmlDeviceGetCount(&n));
    OK(nvmlShutdown());
    assert(nvmlShutdown() == NVML_ERROR_UNINITIALIZED);

    samples[1].bridge++;
    reject();
    samples[1].gpu++;
    reject();
    samples[1].capability[1]--;
    reject();
    samples[1].status[1]--;
    reject();
    samples[0].status[1] = --samples[1].status[1];
    reject();
    samples[0].capability[0] = samples[1].capability[0] = 0x83;
    reject();
    const unsigned invalid[] = {0, 0x40, 3, 0x33, 0x44, 0x83, 0x843, 0x10043};
    for (size_t i = 0; i != sizeof(invalid) / sizeof(*invalid); ++i) {
        for (int j = 0; j < 2; ++j)
            samples[j].status[0] = samples[j].status[1] = invalid[i];
        reject();
    }
    for (unsigned i = 0; i != 2; ++i) {
        samples[0].capability[i] = samples[1].capability[i] = 0x42;
        reject();
        samples[0].capability[i] = samples[1].capability[i] = 0x23;
        reject();
    }

    OK(nvmlInitWithFlags(NVML_INIT_FLAG_NO_ATTACH));
    OK(nvmlInit());
    OK(nvmlShutdown());
    OK(nvmlSystemGetNVMLVersion(name, sizeof(name)));
    assert(!strncmp(name, "OrchardML PCI ", 14));
    BAD(nvmlDeviceGetCount(NULL));
    BAD(nvmlDeviceGetHandleByIndex(1, &d));
    BAD(nvmlDeviceGetHandleByIndex(0, NULL));
    OK(nvmlDeviceGetHandleByIndex(0, &d));
    assert(d);
    BAD(nvmlDeviceGetHandleByPciBusId(NULL, &alias));
    assert(nvmlDeviceGetHandleByPciBusId("0000:02:00.1", &alias) == NVML_ERROR_NOT_FOUND);
    OK(nvmlDeviceGetHandleByPciBusId("0000:02:00.0", &alias));
    assert(d == alias);
    OK(nvmlDeviceGetHandleByPciBusId("00000000:02:00.0", &alias));
    assert(d == alias);
    memset(name, 'A', sizeof(name));
    assert(nvmlDeviceGetName(d, name, strlen("NVIDIA GeForce GTX 1060")) == NVML_ERROR_INSUFFICIENT_SIZE);
    assert(name[0] == 'A');
    OK(nvmlDeviceGetName(d, name, sizeof(name)));
    assert(!strcmp(name, "NVIDIA GeForce GTX 1060"));
    BAD(nvmlDeviceGetPciInfo(d, NULL));
    OK(nvmlDeviceGetPciInfo(d, &pci));
    assert(!strcmp(pci.busIdLegacy, "0000:02:00.0") && !strcmp(pci.busId, "00000000:02:00.0"));
    assert(!pci.domain && pci.bus == 2 && !pci.device);
    assert(pci.pciDeviceId == 0x1c2010de && pci.pciSubSystemId == 0x00241414);
    OK(nvmlDeviceGetIndex(d, &n));
    assert(!n);
    OK(nvmlDeviceGetMaxPcieLinkGeneration(d, &n));
    assert(n == 3);
    OK(nvmlDeviceGetMaxPcieLinkWidth(d, &n));
    assert(n == 4);
    nvmlMemory_t memory = {.total = 17};
    assert(nvmlDeviceGetMemoryInfo(d, &memory) == NVML_ERROR_NOT_SUPPORTED && memory.total == 17);
    int major = -1, minor = -1;
    assert(nvmlDeviceGetCudaComputeCapability(d, &major, &minor) == NVML_ERROR_NOT_SUPPORTED);
    assert(nvmlSystemGetCudaDriverVersion(&major) == NVML_ERROR_NOT_SUPPORTED);
    assert(major == -1 && minor == -1);

    pthread_t threads[4];
    for (unsigned i = 0; i != 4; ++i) assert(!pthread_create(&threads[i], NULL, concurrent, d));
    for (unsigned i = 0; i != 4; ++i) assert(!pthread_join(threads[i], NULL));
    for (int i = 0; i < 2; ++i) samples[i].status[0] = samples[i].status[1] = 0x21;
    OK(nvmlDeviceGetCurrPcieLinkWidth(d, &n));
    assert(n == 2);
    OK(nvmlDeviceGetCurrPcieLinkGeneration(d, &n));
    assert(n == 1);
    ++samples[1].gpu;
    LOST(nvmlDeviceGetIndex(d, &n));
    feed(present);
    LOST(nvmlDeviceGetIndex(d, &n));
    OK(nvmlShutdown());
    OK(nvmlInit());
    BAD(nvmlDeviceGetIndex(d, &n));
    OK(nvmlDeviceGetHandleByIndex(0, &alias));
    assert(alias != d);
    feed((SurfacePCI){.bridge = 11});
    LOST(nvmlDeviceGetIndex(alias, &n));
    OK(nvmlShutdown());
    puts("OrchardML fixture: PCI fields, loss, stale handles and 1200 nested sessions passed.");
    return 0;
}
