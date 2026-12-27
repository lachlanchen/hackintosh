// Inspect the internal SB2 Marvell USB function independently of bluetoothd.
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOCFPlugIn.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/usb/IOUSBLib.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/sysctl.h>
#include <time.h>

static bool number(io_service_t s, CFStringRef key, int value) {
    CFTypeRef v = IORegistryEntryCreateCFProperty(s, key, kCFAllocatorDefault, 0);
    int actual = 0;
    bool ok = v && CFGetTypeID(v) == CFNumberGetTypeID() &&
        CFNumberGetValue(v, kCFNumberIntType, &actual) && actual == value;
    if (v) CFRelease(v);
    return ok;
}

static bool internal(io_service_t s) {
    if (!number(s, CFSTR("idVendor"), 0x1286) || !number(s, CFSTR("idProduct"), 0x204c) ||
        !number(s, CFSTR("locationID"), 0x14300000) || !number(s, CFSTR("bcdDevice"), 0x3201) ||
        !number(s, CFSTR("bDeviceClass"), 224) || !number(s, CFSTR("bDeviceSubClass"), 1) ||
        !number(s, CFSTR("bDeviceProtocol"), 1) || !number(s, CFSTR("bNumConfigurations"), 1))
        return false;
    CFTypeRef built = IORegistryEntryCreateCFProperty(s, CFSTR("Built-In"), kCFAllocatorDefault, 0);
    bool ok = built && CFEqual(built, kCFBooleanTrue);
    if (built) CFRelease(built);
    io_service_t parent = IO_OBJECT_NULL;
    if (!ok || IORegistryEntryGetParentEntry(s, kIOServicePlane, &parent)) return false;
    io_name_t name;
    ok = IOObjectConformsTo(parent, "AppleUSB20XHCIPort") &&
        !IORegistryEntryGetName(parent, name) && !strcmp(name, "HS06") &&
        number(parent, CFSTR("UsbConnector"), 255);
    IOObjectRelease(parent);
    return ok;
}

static io_service_t target(void) {
    io_iterator_t it;
    if (IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching("IOUSBHostDevice"), &it))
        return IO_OBJECT_NULL;
    io_service_t selected = IO_OBJECT_NULL, s;
    unsigned matches = 0;
    while ((s = IOIteratorNext(it))) {
        if (internal(s) && ++matches == 1) selected = s;
        else IOObjectRelease(s);
    }
    bool ok = matches == 1 && IOIteratorIsValid(it);
    IOObjectRelease(it);
    if (!ok && selected) IOObjectRelease(selected);
    return ok ? selected : IO_OBJECT_NULL;
}

// Exact shape observed on HS06. Reject unrelated composite functions and
// validate every alternate, not just the first HCI interface.
static bool supported(const uint8_t *raw, size_t total) {
    if (!raw || total != 177 || raw[0] != 9 || raw[1] != 2 || raw[2] != 177 || raw[3] ||
        raw[4] != 2 || raw[5] != 1) return false;
    unsigned interfaces = 0, remaining = 0, kinds = 0, used = 0;
    for (size_t i = 9; i < total; i += raw[i]) {
        if (total - i < 2 || raw[i] < 2 || raw[i] > total - i) return false;
        if (raw[i+1] == 4) {
            if (remaining || raw[i] != 9 || interfaces >= 7 ||
                raw[i+2] != (interfaces ? 1 : 0) || raw[i+3] != (interfaces ? interfaces-1 : 0) ||
                raw[i+4] != (interfaces ? 2 : 3) || raw[i+5] != 0xe0 ||
                raw[i+6] != 1 || raw[i+7] != 1) return false;
            remaining = raw[i+4];
            used = 0;
            // One bit per endpoint type and direction.
            kinds = interfaces ? 0x0c : 0xb0;
            ++interfaces;
        } else if (raw[i+1] == 5) {
            if (!remaining || raw[i] != 7 || !(raw[i+2] & 15) || (raw[i+2] & 0x70)) return false;
            unsigned addr = 1u << ((raw[i+2] & 15) + (raw[i+2] >> 7) * 16);
            if (used & addr) return false;
            used |= addr;
            unsigned bit = 1u << (((raw[i+3] & 3) << 1) | (raw[i+2] >> 7));
            if (!(kinds & bit)) return false;
            kinds &= ~bit;
            --remaining;
        } else return false;
    }
    return interfaces == 7 && !remaining && !kinds;
}

static bool noInterfaces(io_service_t usb) {
    io_iterator_t it;
    if (IORegistryEntryGetChildIterator(usb, kIOServicePlane, &it)) return false;
    io_service_t child;
    bool clear = true;
    while ((child = IOIteratorNext(it))) {
        if (IOObjectConformsTo(child, "IOUSBHostInterface")) clear = false;
        IOObjectRelease(child);
    }
    clear = clear && IOIteratorIsValid(it);
    IOObjectRelease(it);
    return clear;
}

static bool recordedBuild(void) {
    char build[32];
    size_t size = sizeof(build);
    return !sysctlbyname("kern.osversion", build, &size, NULL, 0) &&
           size == sizeof("24G720") && !memcmp(build, "24G720", size);
}

static bool configure(io_service_t usb, IOUSBDeviceInterface650 **device) {
    if (!recordedBuild() || !noInterfaces(usb)) return false;
    // Never seize, reset, deconfigure, repeat or upload firmware.
    IOReturn rc = (*device)->USBDeviceOpen(device);
    if (rc) {
        printf("Normal open declined: 0x%08x. No change.\n", (unsigned)rc);
        return false;
    }
    UInt8 value = 255;
    bool idle = internal(usb) && noInterfaces(usb) &&
                !(*device)->GetConfiguration(device, &value) && value == 0;
    if (idle) rc = (*device)->SetConfiguration(device, 1);
    bool ok = idle && !rc && !(*device)->GetConfiguration(device, &value) && value == 1;
    IOReturn closed = (*device)->USBDeviceClose(device);
    printf("Requested=%d result=0x%08x configuration=%u closed=%d\n",
           idle, (unsigned)rc, value, closed == 0);
    return ok && !closed;
}

// Do not consume events on behalf of another driver. Both the HCI and
// synchronous audio interfaces must be present and have no service children.
static io_service_t unusedHCI(io_service_t usb) {
    io_iterator_t it;
    if (IORegistryEntryGetChildIterator(usb, kIOServicePlane, &it)) return IO_OBJECT_NULL;
    io_service_t child, hci = IO_OBJECT_NULL;
    unsigned seen = 0;
    bool valid = true;
    while ((child = IOIteratorNext(it))) {
        if (IOObjectConformsTo(child, "IOUSBHostInterface")) {
            unsigned tag = number(child, CFSTR("bInterfaceNumber"), 0) ? 1 :
                           number(child, CFSTR("bInterfaceNumber"), 1) ? 2 : 0;
            io_iterator_t clients = IO_OBJECT_NULL;
            if (!tag || (seen & tag) || !number(child, CFSTR("bConfigurationValue"), 1) ||
                !number(child, CFSTR("bInterfaceClass"), 224) ||
                !number(child, CFSTR("bInterfaceSubClass"), 1) ||
                !number(child, CFSTR("bInterfaceProtocol"), 1) ||
                IORegistryEntryGetChildIterator(child, kIOServicePlane, &clients)) {
                valid = false;
            } else {
                io_service_t client = IOIteratorNext(clients);
                if (client || !IOIteratorIsValid(clients)) valid = false;
                if (client) IOObjectRelease(client);
                IOObjectRelease(clients);
            }
            if (tag == 1 && !hci) {
                IOObjectRetain(child);
                hci = child;
            }
            seen |= tag;
        }
        IOObjectRelease(child);
    }
    valid = valid && seen == 3 && IOIteratorIsValid(it);
    IOObjectRelease(it);
    if (!valid && hci) IOObjectRelease(hci);
    return valid ? hci : IO_OBJECT_NULL;
}

static bool versionReply(const uint8_t *data, size_t size) {
    // HCI Command Complete, Read Local Version Information, success.
    return data && size == 14 && data[0] == 0x0e && data[1] == 12 &&
           data[3] == 1 && data[4] == 0x10 && data[5] == 0;
}

static int versionStatus(const uint8_t *data, size_t size) {
    if (!data || size != 6 || data[0] != 0x0f || data[1] != 4 ||
        data[4] != 1 || data[5] != 0x10) return -1;
    return data[2];
}

static bool beforeVersion(const uint8_t *data, size_t size) {
    if (!data || size < 2 || size != 2u + data[1]) return false;
    if (data[0] == 0xff) return true;
    if (data[0] != 0x0f || size != 6) return false;
    // USB can have a command-credit notice or an earlier command status
    // queued at enumeration. Neither is a Read Local Version result.
    return versionStatus(data, size) <= 0;
}

struct Event {
    uint8_t bytes[256];
    size_t length;
    bool done;
};

static void received(void *ref, IOReturn result, void *length) {
    struct Event *event = ref;
    event->length = result == 0 ? (uintptr_t)length : 0;
    event->done = true;
}

static bool version(io_service_t usb, bool pending) {
    if (!recordedBuild() || !internal(usb)) return false;
    io_service_t service = unusedHCI(usb);
    if (!service) return false;
    IOCFPlugInInterface **plugin = NULL;
    IOUSBInterfaceInterface650 **hci = NULL;
    SInt32 score;
    if (!IOCreatePlugInInterfaceForService(service, kIOUSBInterfaceUserClientTypeID,
                                         kIOCFPlugInInterfaceID, &plugin, &score) && plugin) {
        (*plugin)->QueryInterface(plugin, CFUUIDGetUUIDBytes(kIOUSBInterfaceInterfaceID650), (LPVOID *)&hci);
        (*plugin)->Release(plugin);
    }
    IOObjectRelease(service);
    if (!hci) return false;
    if ((*hci)->USBInterfaceOpen(hci)) {
        (*hci)->Release(hci);
        return false;
    }
    bool ok = false;
    CFRunLoopSourceRef source = NULL;
    UInt8 alt, count, pipe = 0;
    if ((*hci)->GetAlternateSetting(hci, &alt) || alt ||
        (*hci)->GetNumEndpoints(hci, &count) || count != 3) goto close;
    for (UInt8 i = 1; i <= count; ++i) {
        UInt8 dir, addr, type, interval;
        UInt16 size;
        if ((*hci)->GetPipeProperties(hci, i, &dir, &addr, &type, &size, &interval)) goto close;
        if (dir == kUSBIn && type == kUSBInterrupt && size >= 14 && size <= 256) pipe = i;
    }
    if (!pipe || (*hci)->CreateInterfaceAsyncEventSource(hci, &source) || !source) goto close;
    CFRunLoopAddSource(CFRunLoopGetCurrent(), source, kCFRunLoopDefaultMode);
    // The only command this utility can send. No reset, scan, address read,
    // radio mode change or vendor-specific command. Single callback lifetime.
    static struct Event event;
    UInt8 cmd[] = { 0x01, 0x10, 0 };
    IOUSBDevRequestTO req = { .bmRequestType = 0x20, .wLength = sizeof(cmd), .pData = cmd,
                             .noDataTimeout = 500, .completionTimeout = 1000 };
    // The controller may already have a startup notification queued.
    // Arm the interrupt pipe before sending. Never retransmit the command.
    uint64_t until = clock_gettime_nsec_np(CLOCK_MONOTONIC) + 2000000000;
    for (unsigned i = 0; i < 4; i++) {
        event = (struct Event){0};
        if ((*hci)->ReadPipeAsync(hci, pipe, event.bytes, sizeof(event.bytes), received, &event)) break;
        if (!pending && !i) {
            IOReturn sent = (*hci)->ControlRequestTO(hci, 0, &req);
            printf("Version request 0x%08x, bytes=%u\n", (unsigned)sent, (unsigned)req.wLenDone);
            if (sent) {
                (*hci)->AbortPipe(hci, pipe);
                break;
            }
        }
        uint64_t now;
        while (!event.done && (now = clock_gettime_nsec_np(CLOCK_MONOTONIC)) < until) {
            SInt32 state = CFRunLoopRunInMode(kCFRunLoopDefaultMode, (until - now) * 1e-9, true);
            if (state != kCFRunLoopRunHandledSource) break;
        }
        if (!event.done) {
            (*hci)->AbortPipe(hci, pipe);
            break;
        }
        if (event.length < 2 || event.length > sizeof(event.bytes)) break;
        printf("HCI event type=0x%02x bytes=%zu\n", event.bytes[0], event.length);
        if (event.length != 2u + event.bytes[1]) break;
        if (versionReply(event.bytes, event.length)) {
            ok = true;
            printf("%s: HCI %u LMP %u manufacturer %u\n",
                   pending ? "Queued version event only" : "Read Local Version complete",
                   event.bytes[6], event.bytes[9], event.bytes[10] | (event.bytes[11] << 8));
            break;
        }
        int status = versionStatus(event.bytes, event.length);
        if (status >= 0) printf("Read Local Version command status: 0x%02x\n", status);
        if (event.bytes[0] == 0x0f && event.length == 6 && status < 0)
            printf("Unrelated status: opcode=0x%04x status=0x%02x credits=%u\n",
                   event.bytes[4] | (event.bytes[5] << 8), event.bytes[2], event.bytes[3]);
        if (!beforeVersion(event.bytes, event.length)) break;
    }
    CFRunLoopRemoveSource(CFRunLoopGetCurrent(), source, kCFRunLoopDefaultMode);
    CFRelease(source);
close:
    if ((*hci)->USBInterfaceClose(hci)) ok = false;
    (*hci)->Release(hci);
    return ok;
}

static bool describe(io_service_t usb, IOUSBDeviceInterface650 **device, const char *mode) {
    IOUSBConfigurationDescriptorPtr d = NULL;
    UInt8 current = 255;
    IOReturn rc = (*device)->GetConfiguration(device, &current);
    if (rc) {
        printf("Configuration unavailable: 0x%08x\n", (unsigned)rc);
        return false;
    }
    if ((*device)->GetConfigurationDescriptorPtr(device, 0, &d) || !d ||
        d->bDescriptorType != 2 || d->bLength != 9) return false;
    size_t total = CFSwapInt16LittleToHost(d->wTotalLength);
    if (total < 9 || total > 4096) return false;
    printf("Marvell HS06: current=%u advertised=%u interfaces=%u bytes=%zu\n",
           current, d->bConfigurationValue, d->bNumInterfaces, total);
    const uint8_t *raw = (const uint8_t *)d;
    for (size_t i = d->bLength; i < total; i += raw[i]) {
        if (total - i < 2 || raw[i] < 2 || raw[i] > total - i) return false;
        if (raw[i+1] == 4) {
            if (raw[i] < 9) return false;
            printf("Interface %u alt %u endpoints %u class %02x:%02x:%02x\n",
                   raw[i+2], raw[i+3], raw[i+4], raw[i+5], raw[i+6], raw[i+7]);
        }
    }
    bool match = supported(raw, total);
    printf("Recorded Bluetooth layout: %s\n", match ? "yes" : "no");
    if (!strcmp(mode, "--inspect")) return match;
    if (!match) return false;
    if (!strcmp(mode, "--configure")) return current == 0 && configure(usb, device);
    bool pending = !strcmp(mode, "--pending-version");
    return (pending || !strcmp(mode, "--read-version")) && current == 1 && version(usb, pending);
}

int main(int argc, const char **argv) {
    if (argc != 2 || (strcmp(argv[1], "--inspect") && strcmp(argv[1], "--configure") &&
                      strcmp(argv[1], "--read-version") && strcmp(argv[1], "--pending-version"))) return 64;
    io_service_t usb = target();
    if (!usb) return 77;
    IOCFPlugInInterface **plugin = NULL;
    IOUSBDeviceInterface650 **device = NULL;
    SInt32 score = 0;
    IOReturn rc = IOCreatePlugInInterfaceForService(usb, kIOUSBDeviceUserClientTypeID,
                                                  kIOCFPlugInInterfaceID, &plugin, &score);
    if (!rc && plugin) {
        (*plugin)->QueryInterface(plugin, CFUUIDGetUUIDBytes(kIOUSBDeviceInterfaceID650), (LPVOID *)&device);
        (*plugin)->Release(plugin);
    }
    bool ok = device && internal(usb) && describe(usb, device, argv[1]);
    if (device) (*device)->Release(device);
    IOObjectRelease(usb);
    return ok ? 0 : 77;
}
