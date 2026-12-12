// Select a fixed sensor window while idle. This never takes an image.
#include <IOKit/IOKitLib.h>
#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char **argv) {
    if (argc>2 || (argc==2 && strcmp(argv[1],"standard") && strcmp(argv[1],"wide") && strcmp(argv[1],"full"))) {
        fprintf(stderr,"Usage: front-field [standard|wide|full]\n");
        return 2;
    }
    io_service_t s=IOServiceGetMatchingService(kIOMainPortDefault,IOServiceMatching("OrchardFrontVideo"));
    if (!s) return 77;
    CFStringRef key=CFSTR("FrontField");
    CFTypeRef mode=IORegistryEntryCreateCFProperty(s,key,kCFAllocatorDefault,0);
    if (!mode || (!CFEqual(mode,CFSTR("wide")) && !CFEqual(mode,CFSTR("standard")) && !CFEqual(mode,CFSTR("full")))) {
        if (mode) CFRelease(mode);
        IOObjectRelease(s);
        puts("Video trial not loaded.");
        return 77;
    }
    int rc=0;
    if (argc==2) {
        bool wide=!strcmp(argv[1],"wide");
        bool full=!strcmp(argv[1],"full");
        if (geteuid() || IORegistryEntrySetCFProperty(s,full?CFSTR("FrontFull"):CFSTR("FrontWide"),
                (wide || full) ? kCFBooleanTrue : kCFBooleanFalse)!=KERN_SUCCESS) {
            fprintf(stderr,"Stop all camera clients and run as administrator.\n");
            rc=1;
        }
        CFRelease(mode);
        mode=IORegistryEntryCreateCFProperty(s,key,kCFAllocatorDefault,0);
        if (!mode || !CFEqual(mode,full ? CFSTR("full") : wide ? CFSTR("wide") : CFSTR("standard"))) rc=1;
    }
    if (mode) {
        if (!rc) puts(CFEqual(mode,CFSTR("full")) ? "full" : CFEqual(mode,CFSTR("wide")) ? "wide" : "standard");
        CFRelease(mode);
    }
    IOObjectRelease(s);
    return rc;
}
