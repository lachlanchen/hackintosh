// SPDX-License-Identifier: GPL-2.0-only
// Single-use, local, root-only match request. No firmware, credentials or MMIO.
#include <IOKit/IOKitLib.h>
#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <string.h>
#include <sys/sysctl.h>
#include <unistd.h>

#if defined(ORCHARD_TOGGLE)
#define STATION_REVISION "binding-13"
#define STATION_ATTACH "AttachStationV13"
#elif defined(ORCHARD_RECOVERY)
#define STATION_REVISION "binding-12"
#define STATION_ATTACH "AttachStationV12"
#elif defined(ORCHARD_SESSION)
#define STATION_REVISION "binding-11"
#define STATION_ATTACH "AttachStationV11"
#elif defined(ORCHARD_CHANNEL)
#define STATION_REVISION "binding-10"
#define STATION_ATTACH "AttachStationV10"
#elif defined(ORCHARD_PERSONAL)
#define STATION_REVISION "binding-9"
#define STATION_ATTACH "AttachStationV9"
#elif defined(ORCHARD_JOIN)
#define STATION_REVISION "binding-8"
#define STATION_ATTACH "AttachStationV8"
#else
#define STATION_REVISION "binding-7"
#define STATION_ATTACH "AttachStationV7"
#endif

int main(int argc, char **argv) {
    const int activate=argc==2 && !strcmp(argv[1],"--attach");
    if (argc!=1 && !activate) return 2;
    char version[32]={0};
    size_t length=sizeof(version);
    if (sysctlbyname("kern.osversion",version,&length,NULL,0) ||
        length!=sizeof("24G720") || memcmp(version,"24G720",sizeof("24G720"))) return 77;
    io_iterator_t matches=0;
    if (IOServiceGetMatchingServices(kIOMainPortDefault,IOServiceMatching("OrchardNativeGate"),
                                     &matches)!=KERN_SUCCESS) return 77;
    io_service_t gate=IOIteratorNext(matches), extra=IOIteratorNext(matches);
    const int unique=gate && !extra && IOIteratorIsValid(matches);
    IOObjectRelease(matches);
    if (extra) IOObjectRelease(extra);
    if (!unique) {
        if (gate) IOObjectRelease(gate);
        puts("No unique native gate. No device request.");
        return 77;
    }
    CFTypeRef state=IORegistryEntryCreateCFProperty(gate,CFSTR("OrchardNativeState"),NULL,0);
    CFTypeRef revision=IORegistryEntryCreateCFProperty(gate,CFSTR("OrchardNativeRevision"),NULL,0);
    const int valid=revision && CFEqual(revision,CFSTR(STATION_REVISION));
    if (revision) CFRelease(revision);
    const int ready=valid && state && CFEqual(state,CFSTR("waiting"));
    if (state) CFRelease(state);
    int status=ready ? 0 : 77;
    if (!valid) puts("Retired or unknown radio build. Attach blocked. No device request.");
    else if (!ready) puts("Not waiting for a request. Check the loaded profile and class sizes.");
    else if (!activate) puts("Native trial waiting. No device request.");
    else if (geteuid()) { puts("Local administrator required."); status=1; }
    else {
        kern_return_t rc=IORegistryEntrySetCFProperty(gate,CFSTR(STATION_ATTACH),kCFBooleanTrue);
        if (rc!=KERN_SUCCESS) { fprintf(stderr,"Match request refused: 0x%x\n",rc); status=1; }
        else puts("Requested matching. Controller and firmware not yet confirmed.");
    }
    IOObjectRelease(gate);
    return status;
}
