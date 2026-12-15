// No request by default, no combined mode and no configurable PCI address.
#include "RequestBoot.h"
#include "QualificationReport.h"
#import <CoreGraphics/CoreGraphics.h>
#import <SystemConfiguration/SystemConfiguration.h>

static bool fallbackReady(void) {
    io_service_t gpu=uniqueService("IntelAccelerator");
    if (!gpu) return false;
    IOObjectRelease(gpu);
    CGDirectDisplayID displays[16];
    uint32_t count=0;
    if (CGGetActiveDisplayList(16,displays,&count)!=kCGErrorSuccess) return false;
    unsigned panels=0;
    for (uint32_t i=0;i<count;++i) {
        CGDirectDisplayID d=displays[i];
        if (CGDisplayIsBuiltin(d) && CGDisplayIsOnline(d) && CGDisplayIsActive(d) &&
            !CGDisplayIsAsleep(d)) ++panels;
    }
    if (panels!=1) return false;
    id route=CFBridgingRelease(SCDynamicStoreCopyValue(NULL,CFSTR("State:/Network/Global/IPv4")));
    id link=CFBridgingRelease(SCDynamicStoreCopyValue(NULL,CFSTR("State:/Network/Interface/en1/Link")));
    return [route isKindOfClass:NSDictionary.class] && [route[@"PrimaryInterface"] isEqual:@"en1"] &&
        [link isKindOfClass:NSDictionary.class] && link[@"Active"]==(__bridge id)kCFBooleanTrue;
}

static bool markedParent(io_service_t s) {
    io_registry_entry_t pci=IO_OBJECT_NULL;
    if (IORegistryEntryGetParentEntry(s,kIOServicePlane,&pci)!=KERN_SUCCESS) return false;
    const UInt8 one=1;
    NSData *marker=[NSData dataWithBytes:&one length:1];
    bool ok=IOObjectConformsTo(pci,"IOPCIDevice") &&
        [property(pci,CFSTR("pcidebug")) isEqual:@"2:0:0"] &&
        [property(pci,CFSTR("orchard,gp106-manual-trial")) isEqual:marker] &&
        [property(pci,CFSTR("orchard,gp106-memory-trial")) isEqual:marker] &&
        !property(pci,CFSTR("orchard,gp106-aperture-trial")) && !property(pci,CFSTR("orchard,gp106-id-trial"));
    IOObjectRelease(pci);
    return ok;
}

static QualificationReport snapshot(io_service_t s) {
    CFMutableDictionaryRef dict=NULL;
    if (!markedParent(s) || IORegistryEntryCreateCFProperties(s,&dict,NULL,0)!=KERN_SUCCESS) return Stop;
    return report(CFBridgingRelease(dict));
}

#ifdef ORCHARD_CAPACITY_ONLY
static int sizeResult(io_service_t s) {
    id limit=property(s,CFSTR("OrchardAddressableMiB"));
    if ((!exactNumber(limit,6144) && !exactNumber(limit,5760)) || snapshot(s)!=Released)
        return 77;
    printf("Verified 6144 MiB nominal, %u MiB addressable. PCI restored. No allocation or execution.\n",
           [limit unsignedIntValue]);
    return 0;
}

static int measure(io_service_t s) {
    if (snapshot(s)!=WaitingForSize || geteuid()!=0 || !isatty(STDIN_FILENO) ||
        !recordedTable() || !allowedBoot() || !fallbackReady() || snapshot(s)!=WaitingForSize) {
        puts("Capacity preflight refused. No request.");
        return 77;
    }
    if (IORegistryEntrySetCFProperty(s,CFSTR("MeasureGP106Capacity"),kCFBooleanTrue)!=KERN_SUCCESS ||
        snapshot(s)!=Released) {
        puts("Capacity not confirmed. Stop. Do not retry.");
        return 1;
    }
    return sizeResult(s);
}
#endif

static int inspect(io_service_t s, bool identify, bool map) {
    QualificationReport before=snapshot(s);
    if (before==Stop) {
        puts("Unrecognized, incomplete or failed state. Do not retry.");
        return 77;
    }
    if (!identify && !map) {
#ifdef ORCHARD_CAPACITY_ONLY
        if (before==Released) return sizeResult(s);
        if (before==WaitingForSize) {
            puts("Mapping released. Waiting for a separate capacity check. No request.");
            return 0;
        }
#endif
        puts(before==Released ? "Mapping already released. No GPU execution." :
            before==WaitingForIdentity ? "Waiting for identity. No request." :
            "Identity confirmed and PCI state restored. No memory request.");
        return 0;
    }
    if (before!=(identify ? WaitingForIdentity : WaitingForMemory) || geteuid()!=0 ||
        !isatty(STDIN_FILENO) || !recordedTable() || !allowedBoot() || !fallbackReady() ||
        before!=snapshot(s)) {
        puts("Need the exact stage, attended terminal, AC, display and independent network. No request.");
        return 77;
    }
    CFStringRef action=identify ? CFSTR("IdentifyGP106") : CFSTR("QualifyTrainingMemory");
    kern_return_t rc=IORegistryEntrySetCFProperty(s,action,kCFBooleanTrue);
#ifdef ORCHARD_CAPACITY_ONLY
    bool ok=rc==KERN_SUCCESS && snapshot(s)==(identify ? WaitingForMemory : WaitingForSize);
#else
    bool ok=rc==KERN_SUCCESS && snapshot(s)==(identify ? WaitingForMemory : Released);
#endif
    if (!ok) {
        puts("Request not confirmed. Stop and inspect. Never repeat it.");
        return 1;
    }
    puts(identify ? "Exact GP106 identity; original PCI state restored. No mapping requested." :
                    "Training image mapped, compared and released. No GPU execution.");
    return 0;
}

int main(int argc, const char **argv) {
    @autoreleasepool {
        bool identify=argc==2 && !strcmp(argv[1],"--identify");
        bool map=argc==2 && !strcmp(argv[1],"--map-and-release");
#ifdef ORCHARD_CAPACITY_ONLY
        bool size=argc==2 && !strcmp(argv[1],"--measure-capacity");
        if (argc!=1 && !identify && !map && !size) return 2;
#else
        if (argc!=1 && !identify && !map) return 2;
#endif
        bool table=recordedTable(), boot=allowedBoot(), fallback=fallbackReady();
        printf("Recorded DMAR: %s. Mapper boot on AC: %s. Intel panel and en1: %s.\n",
               table ? "yes" : "no",boot ? "yes" : "no",fallback ? "yes" : "no");
        if (!table || !boot || !fallback) {
            puts("Not the approved environment. No request.");
            return 77;
        }
        io_service_t s=uniqueService("OrchardGP106Qualification");
        if (!s) {
            puts("No unique manual GPU trial. No request.");
            return 77;
        }
#ifdef ORCHARD_CAPACITY_ONLY
        int status=size ? measure(s) : inspect(s,identify,map);
#else
        int status=inspect(s,identify,map);
#endif
        IOObjectRelease(s);
        return status;
    }
}
