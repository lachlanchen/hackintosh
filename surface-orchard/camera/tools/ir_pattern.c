// SPDX-License-Identifier: GPL-2.0-only
// This command has no register, frame, address or illumination interface.
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#ifdef ORCHARD_IR_LOCAL
#ifndef ORCHARD_IR_PREVIEW
#error "Local consent requires the passive preview helper"
#endif
#include "IRLocal.h"
#endif
#ifdef ORCHARD_IR_PREVIEW
#include <time.h>
#endif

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

#ifdef ORCHARD_IR_PREVIEW
static int number(io_service_t s,CFStringRef key,int64_t *value) {
    CFTypeRef n=IORegistryEntryCreateCFProperty(s,key,kCFAllocatorDefault,0);
    int ok=n && CFGetTypeID(n)==CFNumberGetTypeID() && !CFNumberIsFloatType(n) &&
           CFNumberGetValue(n,kCFNumberSInt64Type,value);
    if (n) CFRelease(n);
    return ok;
}

static int checked(io_service_t s,CFStringRef status) {
    int64_t abi=0;
    return ready(s,CFSTR("OV7251 vertical bars verified")) &&
        number(s,CFSTR("InfraredPreviewABI"),&abi) && abi==1 &&
        same(s,CFSTR("InfraredPreviewStatus"),status);
}

static int test(io_service_t s,io_iterator_t it,int request) {
    if (!checked(s,CFSTR("tested"))) {
        puts("No unused passive preview check. No request.");
        return 77;
    }
    if (!request) {
        puts("Pattern passed. The driver checks its expiry at authorization. No request.");
        return 0;
    }
    if (geteuid()!=0 || !isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO)) return 77;
#ifdef ORCHARD_IR_LOCAL
    if (!irConfirm(CFSTR("Orchard Camera: one passive infrared still"),
            CFSTR("Test pattern passed. Continue only if both lights are off and Surface Infrared Camera is selected. After Allow, click Still once immediately in Orchard Camera. Do not wait for a countdown. Approval lasts at most 30 seconds. No emitter or saved photo."),
            CFSTR("Allow one still")) ||
        !IOIteratorIsValid(it) || !checked(s,CFSTR("tested"))) return 77;
#else
    puts("One passive infrared still in Orchard Camera. No illuminator or saved photo.");
    puts("If the white indicator went out, both lights are off and you consent, type STILL:");
    fflush(stdout);
    char reply[8]={0};
    if (!fgets(reply,sizeof(reply),stdin) || strcmp(reply,"STILL\n") ||
        !IOIteratorIsValid(it) || !checked(s,CFSTR("tested"))) return 77;
#endif
    int64_t deadline=0;
    if (IORegistryEntrySetCFProperty(s,CFSTR("PermitOnePassivePreview"),kCFBooleanTrue)!=KERN_SUCCESS ||
        !IOIteratorIsValid(it) || !checked(s,CFSTR("armed")) ||
        !number(s,CFSTR("InfraredPreviewDeadlineUS"),&deadline)) {
        puts("Authorization not confirmed. Do not retry.");
        return 1;
    }
    int64_t now=clock_gettime_nsec_np(CLOCK_UPTIME_RAW)/1000;
    if (deadline<=now || deadline-now>30000000) return 1;
    printf("Orchard Camera > Surface Infrared Camera > Still. At most %.1f seconds left.\n",
           (deadline-now)/1000000.0);
    return 0;
}
#else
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
#endif

int main(int argc,char **argv) {
#ifdef ORCHARD_IR_PREVIEW
    const int request=argc==2 && !strcmp(argv[1],"--allow-still");
#else
    const int request=argc==2 && !strcmp(argv[1],"--bars");
#endif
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
