// SPDX-License-Identifier: GPL-2.0-only
// This command has no register, frame, address or illumination interface.
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int same(io_service_t service, CFStringRef name, CFStringRef expected) {
    CFTypeRef value=IORegistryEntryCreateCFProperty(service,name,kCFAllocatorDefault,0);
    int ok=value && CFGetTypeID(value)==CFStringGetTypeID() && CFEqual(value,expected);
    if (value) CFRelease(value);
    return ok;
}

static int available(io_service_t s, CFStringRef key) {
    return same(s,key,CFSTR("idle")) || same(s,key,CFSTR("stream stopped"));
}

static int ready(io_service_t s, CFStringRef status) {
    return same(s,CFSTR("CFBundleIdentifier"),CFSTR("art.lazying.driver.OrchardFrontVideo")) &&
        available(s,CFSTR("FrontCaptureStatus")) && available(s,CFSTR("RearCaptureStatus")) &&
        same(s,CFSTR("InfraredLightStatus"),CFSTR("white indicator GPIO cycled")) &&
        same(s,CFSTR("InfraredIDStatus"),CFSTR("OV7251 standby; SC_REG5 zero")) &&
        same(s,CFSTR("InfraredPatternStatus"),status);
}

static int test(io_service_t s,io_iterator_t it,int request) {
    const CFStringRef waiting=CFSTR("awaiting local request");
    const CFStringRef passed=CFSTR("OV7251 vertical bars verified");
    if (!request && ready(s,passed)) {
        puts("Vertical bars confirmed on this driver instance. No image exported.");
        return 0;
    }
    if (!ready(s,waiting)) {
        puts("Pattern test not armed. No request.");
        return 77;
    }
    if (!request) {
        puts("Guarded standby recorded. The kernel checks expiry on request.");
        return 0;
    }
    if (geteuid()!=0 || !isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO) ||
        !IOIteratorIsValid(it) || !ready(s,waiting)) return 77;
    puts("One sensor test pattern with the white indicator. No illumination or image export.");
    fflush(stdout);
    if (IORegistryEntrySetCFProperty(s,CFSTR("TestIRVerticalPattern"),kCFBooleanTrue)!=KERN_SUCCESS ||
        !IOIteratorIsValid(it) || !ready(s,passed)) {
        puts("Not confirmed. Do not retry. Check the indicator and driver status.");
        return 1;
    }
    puts("Vertical bars confirmed. Check that the white indicator went out.");
    return 0;
}

int main(int argc,char **argv) {
    const int request=argc==2 && !strcmp(argv[1],"--bars");
    if (argc!=1 && !request) return 2;
    io_iterator_t it=0;
    if (IOServiceGetMatchingServices(kIOMainPortDefault,IOServiceMatching("OrchardFrontVideo"),&it)
            !=KERN_SUCCESS || !it) return 77;
    io_service_t service=IOIteratorNext(it),extra=IOIteratorNext(it);
    int rc=service && !extra && IOIteratorIsValid(it) ? test(service,it,request) : 77;
    if (extra) IOObjectRelease(extra);
    if (service) IOObjectRelease(service);
    IOObjectRelease(it);
    return rc;
}
