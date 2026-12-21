// The same cached fields used by tools/check_gpu.py. No device open or user client.
#include "SurfacePCI.h"
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <string.h>

static CFTypeRef property(io_object_t entry, CFStringRef key)
{
    return IORegistryEntryCreateCFProperty(entry, key, kCFAllocatorDefault, 0);
}

static bool word(io_object_t entry, CFStringRef key, uint32_t value)
{
    CFTypeRef data = property(entry, key);
    if (!data) return false;
    value = CFSwapInt32HostToLittle(value);
    bool ok = CFGetTypeID(data) == CFDataGetTypeID() &&
              CFDataGetLength(data) == sizeof(value) &&
              !memcmp(CFDataGetBytePtr(data), &value, sizeof(value));
    CFRelease(data);
    return ok;
}

static bool number(io_object_t entry, CFStringRef key, uint32_t *out)
{
    CFTypeRef n = property(entry, key);
    if (!n) return false;
    int64_t value = 0;
    bool ok = CFGetTypeID(n) == CFNumberGetTypeID() && !CFNumberIsFloatType(n) &&
              CFNumberGetValue(n, kCFNumberSInt64Type, &value) &&
              value >= 0 && value <= UINT32_MAX;
    CFRelease(n);
    if (ok) *out = (uint32_t)value;
    return ok;
}

static bool location(io_object_t entry, bool bridge)
{
    CFTypeRef s = property(entry, CFSTR("pcidebug"));
    if (!s) return false;
    char address[48];
    bool ok = CFGetTypeID(s) == CFStringGetTypeID() &&
              CFStringGetCString(s, address, sizeof(address), kCFStringEncodingASCII) &&
              CFStringGetLength(s) == (CFIndex)strlen(address);
    CFRelease(s);
    if (!ok) return false;
    if (!bridge) return !strcmp(address, "2:0:0");
    if (strncmp(address, "0:28:4", 6)) return false;
    const char *p = address + 6;
    if (!*p) return true;
    // IOPCIFamily can append the secondary and subordinate bus range.
    if (*p++ != '(') return false;
    for (int i = 0; i != 2; ++i) {
        size_t digits = strspn(p, "0123456789");
        if (digits == 0 || digits > 3) return false;
        p += digits;
        if (*p++ != (i ? ')' : ':')) return false;
    }
    return !*p;
}

static bool linkFields(io_object_t device, SurfacePCI *out, int end)
{
    return number(device, CFSTR("IOPCIExpressLinkStatus"), &out->status[end]) &&
           number(device, CFSTR("IOPCIExpressLinkCapabilities"), &out->capability[end]);
}

static bool readBridge(io_object_t port, SurfacePCI *out)
{
    if (!word(port, CFSTR("vendor-id"), 0x8086) || !location(port, true) ||
        IORegistryEntryGetRegistryEntryID(port, &out->bridge) || !out->bridge) return false;

    io_iterator_t children = IO_OBJECT_NULL;
    if (IORegistryEntryCreateIterator(port, kIOServicePlane, kIORegistryIterateRecursively,
                                      &children)) return false;
    bool ok = true;
    io_object_t child;
    while (ok && (child = IOIteratorNext(children))) {
        if (IOObjectConformsTo(child, "IOPCIDevice")) {
            // Only the Microsoft mobile GP106, not a desktop card or another base.
            ok = !out->gpu && location(child, false) &&
                 word(child, CFSTR("vendor-id"), 0x10de) &&
                 word(child, CFSTR("device-id"), 0x1c20) &&
                 word(child, CFSTR("subsystem-vendor-id"), 0x1414) &&
                 word(child, CFSTR("subsystem-id"), 0x0024) &&
                 word(child, CFSTR("revision-id"), 0xa1) &&
                 word(child, CFSTR("class-code"), 0x030200) &&
                 !IORegistryEntryGetRegistryEntryID(child, &out->gpu) &&
                 out->gpu && out->gpu != out->bridge &&
                 linkFields(port, out, 0) && linkFields(child, out, 1);
        }
        IOObjectRelease(child);
    }
    ok = ok && IOIteratorIsValid(children);
    IOObjectRelease(children);
    return ok;
}

bool readSurfacePCI(SurfacePCI *out)
{
    *out = (SurfacePCI){0};
    io_iterator_t devices = IO_OBJECT_NULL;
    CFMutableDictionaryRef match = IOServiceMatching("IOPCIDevice");
    if (!match || IOServiceGetMatchingServices(kIOMainPortDefault, match, &devices)) return false;
    bool ok = true;
    io_object_t device;
    while (ok && (device = IOIteratorNext(devices))) {
        io_name_t name;
        ok = !IORegistryEntryGetName(device, name);
        if (ok && !strcmp(name, "RP05")) ok = !out->bridge && readBridge(device, out);
        IOObjectRelease(device);
    }
    ok = ok && out->bridge && IOIteratorIsValid(devices);
    IOObjectRelease(devices);
    return ok;
}
