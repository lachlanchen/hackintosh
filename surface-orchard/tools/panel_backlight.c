// Read-only by default. Uses the published display control, never MMIO.
#include <ApplicationServices/ApplicationServices.h>
#include <IOKit/graphics/IOGraphicsLib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv) {
    int raise = argc == 2 && !strcmp(argv[1], "--raise");
    int restore = argc == 3 && !strcmp(argv[1], "--restore");
    long previous = -1;
    if (restore) {
        char *end = NULL;
        previous = strtol(argv[2], &end, 10);
        if (end == argv[2] || *end || previous < 0 || previous >= 694) return 2;
    }
    if (argc != 1 && !raise && !restore) return 2;
    CGDirectDisplayID display = CGMainDisplayID();
    if (!CGDisplayIsBuiltin(display) || !CGDisplayIsOnline(display) || CGDisplayIsAsleep(display))
        return 1;
    io_iterator_t it = 0;
    if (IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching("AppleBacklightDisplay"), &it))
        return 1;
    io_service_t service = IOIteratorNext(it), extra = IOIteratorNext(it);
    IOObjectRelease(it);
    if (extra) IOObjectRelease(extra);
    if (!service || extra) {
        if (service) IOObjectRelease(service);
        fprintf(stderr, "Expected exactly one internal backlight service\n");
        return 1;
    }
    SInt32 old = 0, lo = 0, hi = 0;
    CFStringRef key = CFSTR("bklt");
    IOReturn rc = IODisplayGetIntegerRangeParameter(service, 0, key, &old, &lo, &hi);
    if (rc || lo != 0 || hi != 1388 || old < lo || old > hi) {
        fprintf(stderr, "Backlight range unavailable or not the tested Surface range (0x%x)\n", rc);
        IOObjectRelease(service);
        return 1;
    }
    printf("Built-in backlight: %d (range %d..%d)\n", old, lo, hi);
    if ((raise && old < hi / 2) || (restore && old == hi / 2)) {
        SInt32 target = restore ? (SInt32)previous : hi / 2;
        rc = IODisplaySetIntegerParameter(service, 0, key, target);
        if (!rc) {
            SInt32 after = 0;
            rc = IODisplayGetIntegerRangeParameter(service, 0, key, &after, &lo, &hi);
            if (!rc) {
                printf("Backlight readback: %d (previous %d)\n", after, old);
                if (after != target) rc = kIOReturnNotReady;
            }
        }
        if (rc) fprintf(stderr, "Backlight adjustment not confirmed (0x%x); no retry\n", rc);
    }
    IOObjectRelease(service);
    return rc != kIOReturnSuccess;
}
