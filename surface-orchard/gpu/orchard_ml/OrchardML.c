// A read-only subset of the NVML ABI. Link explicitly to libOrchardML, not to
// libnvidia-ml. The PCI registry cannot vouch for CUDA, VRAM or sensor readings.
#define NVML_NO_UNVERSIONED_FUNC_DEFS
#include <nvml.h>
#include "SurfacePCI.h"
#include <limits.h>
#include <pthread.h>
#include <string.h>

#define API __attribute__((visibility("default")))
static const char model[] = "NVIDIA GeForce GTX 1060";
static const char legacy[] = "0000:02:00.0";
static const char bdf[] = "00000000:02:00.0";
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned refs;
static uintptr_t ticket;
static bool lost;
static SurfacePCI opened;
typedef struct { unsigned gen, width, maxGen, maxWidth; } Link;

static bool validWidth(unsigned width, unsigned limit)
{
    return width && width <= limit && !(width & (width - 1));
}

// The Surface port limits the x16 endpoint to four lanes. Do not report
// one end's negotiated speed while the other end is still training.
static bool decode(const SurfacePCI *s, Link *link)
{
    *link = (Link){0, 0, 3, 16};
    for (unsigned i = 0; i != 2; ++i) {
        unsigned status = s->status[i], cap = s->capability[i];
        unsigned gen = status & 15, width = (status >> 4) & 63;
        unsigned maxGen = cap & 15, maxWidth = (cap >> 4) & 63;
        if (status > UINT16_MAX || (status & 0x800) || !gen || gen > maxGen || maxGen > 3 ||
            !validWidth(width, 4) || !validWidth(maxWidth, 16) || width > maxWidth ||
            (i && (gen != link->gen || width != link->width))) return false;
        link->gen = gen;
        link->width = width;
        if (maxGen < link->maxGen) link->maxGen = maxGen;
        if (maxWidth < link->maxWidth) link->maxWidth = maxWidth;
    }
    return link->maxWidth <= 4;
}

static bool sameDevice(const SurfacePCI *a, const SurfacePCI *b)
{
    return a->bridge == b->bridge && a->gpu == b->gpu &&
           !memcmp(a->capability, b->capability, sizeof(a->capability));
}

static bool snapshot(SurfacePCI *s, Link *link)
{
    SurfacePCI other;
    return readSurfacePCI(s) && s->bridge && s->gpu != s->bridge &&
           readSurfacePCI(&other) && sameDevice(s, &other) &&
           !memcmp(s->status, other.status, sizeof(s->status)) &&
           (!s->gpu || decode(s, link));
}

static nvmlReturn_t refresh(Link *link)
{
    if (!refs) return NVML_ERROR_UNINITIALIZED;
    SurfacePCI s;
    if (lost || !snapshot(&s, link) || !sameDevice(&opened, &s)) {
        lost = true;
        return NVML_ERROR_GPU_IS_LOST;
    }
    return NVML_SUCCESS;
}

API nvmlReturn_t nvmlInitWithFlags(unsigned flags)
{
    if (flags & ~(NVML_INIT_FLAG_NO_GPUS | NVML_INIT_FLAG_NO_ATTACH))
        return NVML_ERROR_INVALID_ARGUMENT;
    pthread_mutex_lock(&lock);
    Link link;
    nvmlReturn_t rc = NVML_SUCCESS;
    if (refs == UINT_MAX || ticket == UINTPTR_MAX) rc = NVML_ERROR_UNKNOWN;
    else if (refs) rc = refresh(&link);
    else if (!snapshot(&opened, &link)) rc = NVML_ERROR_UNKNOWN;
    if (!rc && !opened.gpu && !(flags & NVML_INIT_FLAG_NO_GPUS))
        rc = NVML_ERROR_DRIVER_NOT_LOADED;
    if (!rc) {
        // Opaque generation number, never dereferenced. Old handles must not
        // become valid again after shutdown, even if a registry ID is reused.
        if (!refs) {
            ++ticket;
            lost = false;
        }
        ++refs;
    }
    pthread_mutex_unlock(&lock);
    return rc;
}

API nvmlReturn_t nvmlInit_v2(void) { return nvmlInitWithFlags(0); }

API nvmlReturn_t nvmlShutdown(void)
{
    pthread_mutex_lock(&lock);
    nvmlReturn_t rc = refs ? NVML_SUCCESS : NVML_ERROR_UNINITIALIZED;
    if (refs && !--refs) opened = (SurfacePCI){0};
    pthread_mutex_unlock(&lock);
    return rc;
}

API const char *nvmlErrorString(nvmlReturn_t result)
{
    switch (result) {
        case NVML_SUCCESS: return "Success";
        case NVML_ERROR_UNINITIALIZED: return "OrchardML is not initialized";
        case NVML_ERROR_INVALID_ARGUMENT: return "Invalid argument";
        case NVML_ERROR_DRIVER_NOT_LOADED: return "No Surface GP106 enumerated";
        case NVML_ERROR_GPU_IS_LOST: return "Surface PCI device or link changed";
        case NVML_ERROR_NOT_FOUND: return "No matching PCI device";
        case NVML_ERROR_INSUFFICIENT_SIZE: return "Insufficient buffer";
        case NVML_ERROR_NOT_SUPPORTED: return "Not available from cached PCI data";
        default: return "Unknown or unstable Surface PCI state";
    }
}

static nvmlReturn_t copyString(char *out, unsigned size, const char *text)
{
    if (!out) return NVML_ERROR_INVALID_ARGUMENT;
    size_t length = strlen(text) + 1;
    if (size < length) return NVML_ERROR_INSUFFICIENT_SIZE;
    memcpy(out, text, length);
    return NVML_SUCCESS;
}

API nvmlReturn_t nvmlSystemGetNVMLVersion(char *version, unsigned length)
{
    pthread_mutex_lock(&lock);
    nvmlReturn_t rc = refs ? copyString(version, length, "OrchardML PCI 0.1") : NVML_ERROR_UNINITIALIZED;
    pthread_mutex_unlock(&lock);
    return rc;
}

API nvmlReturn_t nvmlDeviceGetCount_v2(unsigned *count)
{
    if (!count) return NVML_ERROR_INVALID_ARGUMENT;
    pthread_mutex_lock(&lock);
    Link link;
    nvmlReturn_t rc = refresh(&link);
    if (!rc) *count = opened.gpu ? 1 : 0;
    pthread_mutex_unlock(&lock);
    return rc;
}

static nvmlReturn_t handle(nvmlDevice_t *out, nvmlReturn_t missing)
{
    if (!out) return NVML_ERROR_INVALID_ARGUMENT;
    pthread_mutex_lock(&lock);
    Link link;
    nvmlReturn_t rc = refresh(&link);
    if (!rc && !opened.gpu) rc = missing;
    if (!rc) *out = (nvmlDevice_t)ticket;
    pthread_mutex_unlock(&lock);
    return rc;
}

API nvmlReturn_t nvmlDeviceGetHandleByIndex_v2(unsigned index, nvmlDevice_t *out)
{
    return index ? NVML_ERROR_INVALID_ARGUMENT : handle(out, NVML_ERROR_INVALID_ARGUMENT);
}

API nvmlReturn_t nvmlDeviceGetHandleByPciBusId_v2(const char *id, nvmlDevice_t *out)
{
    if (!id || !out) return NVML_ERROR_INVALID_ARGUMENT;
    if (strcmp(id, legacy) && strcmp(id, bdf)) return NVML_ERROR_NOT_FOUND;
    return handle(out, NVML_ERROR_NOT_FOUND);
}

static nvmlReturn_t deviceLink(nvmlDevice_t device, Link *link)
{
    pthread_mutex_lock(&lock);
    nvmlReturn_t rc = NVML_ERROR_UNINITIALIZED;
    if (refs) rc = opened.gpu && (uintptr_t)device == ticket ?
                    refresh(link) : NVML_ERROR_INVALID_ARGUMENT;
    pthread_mutex_unlock(&lock);
    return rc;
}

API nvmlReturn_t nvmlDeviceGetName(nvmlDevice_t device, char *name, unsigned length)
{
    Link link;
    nvmlReturn_t rc = deviceLink(device, &link);
    return rc ? rc : copyString(name, length, model);
}

API nvmlReturn_t nvmlDeviceGetPciInfo_v3(nvmlDevice_t device, nvmlPciInfo_t *pci)
{
    _Static_assert(sizeof(pci->busId) >= sizeof(bdf), "NVML busId layout");
    _Static_assert(sizeof(pci->busIdLegacy) >= sizeof(legacy), "NVML legacy busId layout");
    if (!pci) return NVML_ERROR_INVALID_ARGUMENT;
    Link link;
    nvmlReturn_t rc = deviceLink(device, &link);
    if (rc) return rc;
    *pci = (nvmlPciInfo_t){.domain = 0, .bus = 2, .device = 0,
                           .pciDeviceId = 0x1c2010de, .pciSubSystemId = 0x00241414};
    memcpy(pci->busId, bdf, sizeof(bdf));
    memcpy(pci->busIdLegacy, legacy, sizeof(legacy));
    return NVML_SUCCESS;
}

#define FIELD(name, value) \
    API nvmlReturn_t name(nvmlDevice_t device, unsigned *out) \
    { \
        if (!out) return NVML_ERROR_INVALID_ARGUMENT; \
        Link link; \
        nvmlReturn_t rc = deviceLink(device, &link); \
        if (!rc) *out = (value); \
        return rc; \
    }

FIELD(nvmlDeviceGetIndex, 0)
FIELD(nvmlDeviceGetCurrPcieLinkGeneration, link.gen)
FIELD(nvmlDeviceGetCurrPcieLinkWidth, link.width)
FIELD(nvmlDeviceGetMaxPcieLinkGeneration, link.maxGen)
FIELD(nvmlDeviceGetMaxPcieLinkWidth, link.maxWidth)

static nvmlReturn_t unavailable(nvmlDevice_t device, const void *out)
{
    Link link;
    nvmlReturn_t rc = deviceLink(device, &link);
    if (rc) return rc;
    return out ? NVML_ERROR_NOT_SUPPORTED : NVML_ERROR_INVALID_ARGUMENT;
}

API nvmlReturn_t nvmlDeviceGetMemoryInfo(nvmlDevice_t device, nvmlMemory_t *memory)
{
    return unavailable(device, memory);
}

API nvmlReturn_t nvmlDeviceGetMemoryInfo_v2(nvmlDevice_t device, nvmlMemory_v2_t *memory)
{
    return unavailable(device, memory);
}

API nvmlReturn_t nvmlDeviceGetCudaComputeCapability(nvmlDevice_t device, int *major, int *minor)
{
    return unavailable(device, major ? minor : NULL);
}

static nvmlReturn_t noDriver(const void *out)
{
    pthread_mutex_lock(&lock);
    nvmlReturn_t rc = refs ? NVML_ERROR_NOT_SUPPORTED : NVML_ERROR_UNINITIALIZED;
    pthread_mutex_unlock(&lock);
    return out ? rc : NVML_ERROR_INVALID_ARGUMENT;
}

API nvmlReturn_t nvmlSystemGetDriverVersion(char *version, unsigned length)
{
    return noDriver(length ? version : NULL);
}

API nvmlReturn_t nvmlSystemGetCudaDriverVersion(int *version) { return noDriver(version); }
API nvmlReturn_t nvmlSystemGetCudaDriverVersion_v2(int *version) { return noDriver(version); }
