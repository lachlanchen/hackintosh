// No request by default, no combined mode and no configurable PCI address.
#include "RequestEnvironment.h"

#ifdef ORCHARD_CAPACITY_ONLY
static int sizeResult(io_service_t s) {
#ifdef ORCHARD_INVENTORY_ONLY
    CFMutableDictionaryRef dict=NULL;
    if (!markedParent(s) || IORegistryEntryCreateCFProperties(s,&dict,NULL,0)!=KERN_SUCCESS)
        return 77;
    NSDictionary *d=CFBridgingRelease(dict);
    switch (report(d)) {
    case InitNeeded:
        puts("Firmware marker clear. PCI restored; no engine table or VRAM read. Do not retry.");
        return 77;
    case UnknownEngines:
        puts("Unrecognized engine table. PCI restored; no VRAM read. Do not retry.");
        return 77;
    case Released:
        printf("Firmware marker set. Copy mask 0x%x, unshared lists 0x%x; "
               "6144 MiB nominal, %u MiB addressable. PCI restored. No queue or execution.\n",
               [d[@"OrchardCopyMask"] unsignedIntValue],[d[@"OrchardUnsharedMask"] unsignedIntValue],
               [d[@"OrchardAddressableMiB"] unsignedIntValue]);
        return 0;
    default:
        puts("Inventory not confirmed. Stop. Do not retry.");
        return 77;
    }
#else
    id limit=property(s,CFSTR("OrchardAddressableMiB"));
    if ((!exactNumber(limit,6144) && !exactNumber(limit,5760)) || snapshot(s)!=Released)
        return 77;
    printf("Verified 6144 MiB nominal, %u MiB addressable. PCI restored. No allocation or execution.\n",
           [limit unsignedIntValue]);
    return 0;
#endif
}

static int measure(io_service_t s) {
    if (snapshot(s)!=WaitingForSize || geteuid()!=0 || !isatty(STDIN_FILENO) ||
        !recordedTable() || !allowedBoot() || !fallbackReady() || snapshot(s)!=WaitingForSize) {
        puts("Capacity preflight refused. No request.");
        return 77;
    }
#ifdef ORCHARD_INVENTORY_ONLY
    if (IORegistryEntrySetCFProperty(s,CFSTR("InspectGP106Inventory"),kCFBooleanTrue)!=KERN_SUCCESS) {
#else
    if (IORegistryEntrySetCFProperty(s,CFSTR("MeasureGP106Capacity"),kCFBooleanTrue)!=KERN_SUCCESS ||
        snapshot(s)!=Released) {
#endif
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
#ifdef ORCHARD_INVENTORY_ONLY
        if (before==InitNeeded || before==UnknownEngines) return sizeResult(s);
#endif
        if (before==Released) return sizeResult(s);
        if (before==WaitingForSize) {
#ifdef ORCHARD_INVENTORY_ONLY
            puts("Mapping released. Waiting for a separate inventory check. No request.");
#else
            puts("Mapping released. Waiting for a separate capacity check. No request.");
#endif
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
#ifdef ORCHARD_INVENTORY_ONLY
        bool size=argc==2 && !strcmp(argv[1],"--inspect-engines");
#else
        bool size=argc==2 && !strcmp(argv[1],"--measure-capacity");
#endif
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
