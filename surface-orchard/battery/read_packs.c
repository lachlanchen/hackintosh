#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <stdio.h>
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
int main(void) {
    io_iterator_t it=IO_OBJECT_NULL;
    if (IOServiceGetMatchingServices(kIOMainPortDefault,IOServiceMatching("SurfaceSerialHubDriver"),&it))
        return 77;
    io_service_t hub=IOIteratorNext(it), other=IOIteratorNext(it);
    IOObjectRelease(it);
    int rc=77;
    if (other) { IOObjectRelease(other); goto out; }
    if (!hub || !equals(hub,CFSTR("CFBundleIdentifier"),CFSTR("com.xavier.BigSurface")) ||
        !equals(hub,CFSTR("OrchardSB2BatteryTrial"),kCFBooleanTrue)) goto out;
    rc=1;
    IOReturn r=IORegistryEntrySetCFProperty(hub,CFSTR("OrchardReadPacks"),kCFBooleanTrue);
    if (r!=kIOReturnSuccess) { fprintf(stderr,"Pack read rejected (0x%x)\n",r); goto out; }
    for (unsigned i=0;i<25;++i) {
        if (equals(hub,CFSTR("OrchardPackState"),CFSTR("complete"))) { rc=0; break; }
        if (!equals(hub,CFSTR("OrchardPackState"),CFSTR("pending"))) break;
        usleep(100000);
    }
    puts(rc ? "No complete snapshot" : "Both pack slots checked. Run python3 tools/battery_status.py now.");
out:
    if (hub) IOObjectRelease(hub);
    if (rc==77) fputs("No unique, opted-in battery trial. No request sent.\n",stderr);
    return rc;
}
