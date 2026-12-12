#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#if defined(ORCHARD_IR_ID)
#define TRIAL_CLASS "OrchardFrontVideo"
#define TRIAL_ACTION "ReadInfraredID"
#define TRIAL_SUCCESS "OV7251 ID 0x7750 in standby"
#define TRIAL_STATUS "InfraredIDStatus"
#elif defined(ORCHARD_REAR_BARS)
#define TRIAL_CLASS "OrchardFrontVideo"
#define TRIAL_ACTION "TestRearBars"
#define TRIAL_SUCCESS "OV8865 bars verified"
#define TRIAL_STATUS "RearPatternStatus"
#elif defined(ORCHARD_REAR_ID)
#define TRIAL_CLASS "OrchardFrontVideo"
#define TRIAL_ACTION "ReadRearID"
#define TRIAL_SUCCESS "OV8865 ID 0x008865"
#define TRIAL_STATUS "RearIDStatus"
#elif defined(ORCHARD_FIXED_FRAME)
#define TRIAL_CLASS "OrchardFrontFrame"
#define TRIAL_ACTION "TestFrontFrame"
#define TRIAL_SUCCESS "complete nonuniform test-mode frame"
#else
#define TRIAL_CLASS "OrchardFrontID"
#define TRIAL_ACTION "ReadFrontID"
#define TRIAL_SUCCESS "OV5693 ID 0x5690"
#endif
#ifndef TRIAL_STATUS
#define TRIAL_STATUS "ProbeResult"
#endif

int main(int argc, char **argv)
{
    int probe = argc == 2 && !strcmp(argv[1], "--probe");
    CFStringRef action=CFSTR(TRIAL_ACTION);
#ifdef ORCHARD_FIXED_FRAME
    if (argc==2 && !strcmp(argv[1],"--crop")) { probe=1; action=CFSTR("TestFrontCrop"); }
#endif
    if (argc != 1 && !probe) return 2;
    io_service_t s = IOServiceGetMatchingService(kIOMainPortDefault,IOServiceMatching(TRIAL_CLASS));
    if (!s) { puts(TRIAL_CLASS " not attached; sensor not powered."); return 77; }
#if defined(ORCHARD_REAR_ID) || defined(ORCHARD_REAR_BARS) || defined(ORCHARD_IR_ID)
    CFTypeRef marker = IORegistryEntryCreateCFProperty(s,CFSTR(TRIAL_STATUS),kCFAllocatorDefault,0);
    if (!marker) { IOObjectRelease(s); puts("Requested camera diagnostic not loaded."); return 77; }
#if defined(ORCHARD_REAR_BARS) || defined(ORCHARD_IR_ID)
    if (probe && !CFEqual(marker,CFSTR("idle"))) {
        CFRelease(marker); IOObjectRelease(s); puts("Camera diagnostic already used."); return 1;
    }
#endif
    CFRelease(marker);
#endif
    int result = 0;
    if (probe) {
        if (geteuid()) { IOObjectRelease(s); puts("Test requires local administrator access."); return 1; }
        kern_return_t rc = IORegistryEntrySetCFProperty(s,action,kCFBooleanTrue);
        if (rc != KERN_SUCCESS) result = 1;
    }
    CFTypeRef state = IORegistryEntryCreateCFProperty(s,CFSTR(TRIAL_STATUS),kCFAllocatorDefault,0);
    char status[128];
    if (state && CFGetTypeID(state)==CFStringGetTypeID() &&
        CFStringGetCString((CFStringRef)state,status,sizeof(status),kCFStringEncodingUTF8)) {
        puts(status);
        if (probe && strcmp(status,TRIAL_SUCCESS)) result=1;
    } else result=1;
    if (state) CFRelease(state);
    IOObjectRelease(s);
    return result;
}
