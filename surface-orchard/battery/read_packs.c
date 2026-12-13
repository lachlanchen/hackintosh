#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static CFTypeRef property(io_service_t service, CFStringRef key) {
    return IORegistryEntryCreateCFProperty(service,key,kCFAllocatorDefault,0);
}
static int equals(io_service_t service,CFStringRef key,CFTypeRef expected) {
    CFTypeRef v=property(service,key);
    int ok=v && CFEqual(v,expected);
    if (v) CFRelease(v);
    return ok;
}
int main(int argc, char **argv) {
    if (argc!=2 || (strcmp(argv[1],"--check") && strcmp(argv[1],"--read"))) {
        fputs("Usage: read-packs --check | --read\n",stderr);
        return 64;
    }
    io_iterator_t it=IO_OBJECT_NULL;
    if (IOServiceGetMatchingServices(kIOMainPortDefault,IOServiceMatching("SurfaceSerialHubDriver"),&it))
        return 77;
    io_service_t hub=IOIteratorNext(it), other=IOIteratorNext(it);
    IOObjectRelease(it);
    int rc=77;
    if (other) { IOObjectRelease(other); goto out; }
    if (!hub || !equals(hub,CFSTR("CFBundleIdentifier"),CFSTR("com.xavier.BigSurface")) ||
        !equals(hub,CFSTR("OrchardSB2BatteryTrial"),kCFBooleanTrue) ||
        !equals(hub,CFSTR("OrchardPackEvents"),kCFBooleanTrue)) goto out;
    if (!strcmp(argv[1],"--check")) {
        puts("Event-aware battery trial present. No request sent.");
        rc=0;
        goto out;
    }
    if (geteuid()!=0) {
        fputs("The manual read requires local administrator access. No request sent.\n",stderr);
        rc=1;
        goto out;
    }
    rc=1;
    IOReturn r=IORegistryEntrySetCFProperty(hub,CFSTR("OrchardReadPacks"),kCFBooleanTrue);
    if (r!=kIOReturnSuccess) { fprintf(stderr,"Pack read rejected (0x%x)\n",r); goto out; }
    for (unsigned i=0;i<25;++i) {
        CFTypeRef state=property(hub,CFSTR("OrchardPackState"));
        if (!state) break;
        int pending=CFEqual(state,CFSTR("pending"));
        if (CFEqual(state,CFSTR("complete"))) rc=0;
        CFRelease(state);
        if (!pending) break;
        usleep(100000);
    }
    puts(rc ? "No complete snapshot" : "Both pack slots checked. Run ./orchard battery now.");
out:
    if (hub) IOObjectRelease(hub);
    if (rc==77) fputs("No unique, opted-in battery trial. No request sent.\n",stderr);
    return rc;
}
