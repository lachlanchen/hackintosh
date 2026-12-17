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
#ifdef ORCHARD_BOARD_WINDOW
        puts("Firmware marker clear. PCI restored. Separate board request eligible. No ROM read.");
        return 0;
    case BoardBlocked:
        printf("Board layout unavailable (%s). PCI restored. Stop; do not retry.\n",
               [d[@"OrchardBoardState"] UTF8String]);
        return 77;
    case BoardChecked:
        printf("Board layout only: version 0x%08x, %u image(s), pre-OS %s. "
               "PCI restored. No initialization or execution.\n",
               [d[@"OrchardBoardVersion"] unsignedIntValue],[d[@"OrchardBoardImages"] unsignedIntValue],
               [d[@"OrchardBoardPreOS"] boolValue] ? "present" : "absent");
#ifdef ORCHARD_BOOT_LIMITS
        {
            const unsigned init=[d[@"OrchardInitBlocks"] unsignedIntValue];
            const unsigned both=[d[@"OrchardCombinedBlocks"] unsignedIntValue];
            printf("Minimum PMU blocks of 256 bytes: DEVINIT %u IMEM, %u DMEM. ",init>>16,init&65535);
            if (both) printf("Including PRE_OS: %u IMEM, %u DMEM. ",both>>16,both&65535);
#ifdef ORCHARD_PMU_WINDOW
            const unsigned word=[d[@"OrchardPmuResult"] unsignedIntValue];
            const unsigned status=word>>28;
            if (status==OrchardPmuReset || status==OrchardPmuOccupied) {
                printf("PMU %s; sizes not read. Stop.\n",status==OrchardPmuReset ? "in reset" : "occupied");
                return 77;
            }
            printf("Observed %u IMEM, %u DMEM. %s\n",(word>>16)&511,word&511,
                   status==OrchardPmuFits ? "Fits only; no ownership or execution." : "Insufficient. Stop.");
            if (status!=OrchardPmuFits) return 77;
#else
            puts("Installed PMU capacity unknown.");
#endif
        }
#endif
        return 0;
#else
        puts("Firmware marker clear. PCI restored; no engine table or VRAM read. Do not retry.");
        return 77;
#endif
    case UnknownEngines:
#ifdef ORCHARD_ENGINE_PATHS
        if (!([d[@"OrchardEnginePaths"] unsignedIntValue]&ORCHARD_PATH_MEMORY)) {
            puts("Framebuffer disabled. PCI restored; engine table and VRAM skipped. Do not retry.");
            return 77;
        }
#endif
        puts("Unrecognized engine table. PCI restored; no VRAM read. Do not retry.");
        return 77;
    case Released:
#ifdef ORCHARD_ENGINE_PATHS
        {
            unsigned word=[d[@"OrchardEnginePaths"] unsignedIntValue];
            printf("CE masks: domain known 0x%x, enabled 0x%x, index in range 0x%x. "
                   "PBDMA enables 0x%x, shared path 0x%x/0x3f, GR domain %s. No route test.\n",
                   word&15,(word>>4)&15,(word>>8)&15,(word>>12)&15,(word>>16)&63,
                   word&(1u<<23) ? "enabled" : word&(1u<<22) ? "off" : "unknown");
        }
#endif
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
#ifdef ORCHARD_BOARD_WINDOW
static int inspectBoard(io_service_t s) {
    if (snapshot(s)!=InitNeeded || geteuid()!=0 || !isatty(STDIN_FILENO) ||
        !recordedTable() || !allowedBoot() || !fallbackReady() || snapshot(s)!=InitNeeded) {
        puts("Board preflight refused. No request.");
        return 77;
    }
#ifdef ORCHARD_BOARD_AUDIT
    if (IORegistryEntrySetCFProperty(s,CFSTR("AuditGP106BoardLayout"),kCFBooleanTrue)!=KERN_SUCCESS) {
        CFMutableDictionaryRef raw=NULL;
        if (markedParent(s) && IORegistryEntryCreateCFProperties(s,&raw,NULL,0)==KERN_SUCCESS) {
            NSDictionary *d=CFBridgingRelease(raw);
            if ([d[@"OrchardBoardState"] isEqual:@"read-not-confirmed"]) {
                for (NSString *key in @[@"OrchardBoardStep",@"OrchardBoardFault",
                                         @"OrchardBoardTransaction",@"OrchardBoardCleanup"]) {
                    NSString *value=d[key];
                    NSCharacterSet *allowed=[NSCharacterSet characterSetWithCharactersInString:
                                             @"abcdefghijklmnopqrstuvwxyz-"];
                    if ([value isKindOfClass:NSString.class] && value.length && value.length<=40 &&
                        [value rangeOfCharacterFromSet:allowed.invertedSet].location==NSNotFound)
                        printf("%s: %s\n",key.UTF8String,value.UTF8String);
                }
            }
        }
#else
    if (IORegistryEntrySetCFProperty(s,CFSTR("CheckGP106BoardLayout"),kCFBooleanTrue)!=KERN_SUCCESS) {
#endif
        puts("Board check not confirmed. Stop. Do not retry.");
        return 1;
    }
    QualificationReport after=snapshot(s);
    if (after!=BoardChecked && after!=BoardBlocked) {
        puts("Missing final board report. Stop. Do not retry.");
        return 77;
    }
    return sizeResult(s);
}
#endif
#endif

static int inspect(io_service_t s, bool identify, bool map) {
    QualificationReport before=snapshot(s);
    if (before==Stop) {
        puts("Unrecognized, incomplete or failed state. Do not retry.");
        return 77;
    }
    if (!identify && !map) {
#ifdef ORCHARD_BOARD_AUDIT
        if (before==UnusedRetired) {
            puts("Unused GPU retired on this boot. No identification, mapping or board request.");
            return 0;
        }
#endif
#ifdef ORCHARD_CAPACITY_ONLY
#ifdef ORCHARD_INVENTORY_ONLY
#ifdef ORCHARD_BOARD_WINDOW
        if (before==BoardChecked || before==BoardBlocked) return sizeResult(s);
#endif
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
#ifdef ORCHARD_HOST_SURVEY
                    "Training image checked; 12 direct copy pages verified and released. No GPU execution.");
#else
                    "Training image mapped, compared and released. No GPU execution.");
#endif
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
#ifdef ORCHARD_BOARD_WINDOW
        bool board=argc==2 && !strcmp(argv[1],"--inspect-board");
#ifdef ORCHARD_BOARD_AUDIT
        bool decline=argc==2 && !strcmp(argv[1],"--station-only");
        if (argc!=1 && !identify && !map && !size && !board && !decline) return 2;
#else
        if (argc!=1 && !identify && !map && !size && !board) return 2;
#endif
#else
        if (argc!=1 && !identify && !map && !size) return 2;
#endif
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
#ifdef ORCHARD_BOARD_WINDOW
#ifdef ORCHARD_BOARD_AUDIT
        if (decline) {
            const bool ok=snapshot(s)==WaitingForIdentity && geteuid()==0 && isatty(STDIN_FILENO) &&
                recordedTable() && allowedBoot() && fallbackReady() && snapshot(s)==WaitingForIdentity &&
                IORegistryEntrySetCFProperty(s,CFSTR("RetireUnusedGP106"),kCFBooleanTrue)==KERN_SUCCESS &&
                snapshot(s)==UnusedRetired;
            IOObjectRelease(s);
            puts(ok ? "Unused GPU retired for this boot. No PCI request or radio start." :
                      "GPU retirement unconfirmed. Stop. Do not retry.");
            return ok ? 0 : 77;
        }
#endif
        int status=board ? inspectBoard(s) : size ? measure(s) : inspect(s,identify,map);
#elif defined(ORCHARD_CAPACITY_ONLY)
        int status=size ? measure(s) : inspect(s,identify,map);
#else
        int status=inspect(s,identify,map);
#endif
        IOObjectRelease(s);
        return status;
    }
}
