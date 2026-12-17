#pragma once
#include "RequestDesktop.h"
#include "QualificationReport.h"

static bool markedParent(io_service_t s) {
    io_registry_entry_t pci=IO_OBJECT_NULL;
    if (IORegistryEntryGetParentEntry(s,kIOServicePlane,&pci)!=KERN_SUCCESS) return false;
    const UInt8 one=1;
    NSData *marker=[NSData dataWithBytes:&one length:1];
    bool ok=IOObjectConformsTo(pci,"IOPCIDevice") &&
        [property(pci,CFSTR("pcidebug")) isEqual:@"2:0:0"] &&
        [property(pci,CFSTR("orchard,gp106-manual-trial")) isEqual:marker] &&
        [property(pci,CFSTR("orchard,gp106-memory-trial")) isEqual:marker] &&
#ifdef ORCHARD_BOARD_WINDOW
        [property(pci,CFSTR("orchard,gp106-board-trial")) isEqual:marker] &&
#ifdef ORCHARD_ENGINE_PATHS
        [property(pci,CFSTR("orchard,gp106-path-trial")) isEqual:marker] &&
#ifdef ORCHARD_POWER_DRAIN
        [property(pci,CFSTR("orchard,gp106-drain-trial")) isEqual:marker] &&
#ifdef ORCHARD_DOMAIN_LEASE
        [property(pci,CFSTR("orchard,gp106-lease-trial")) isEqual:marker] &&
#ifdef ORCHARD_HOST_SURVEY
        [property(pci,CFSTR("orchard,gp106-host-trial")) isEqual:marker] &&
#ifdef ORCHARD_BOOT_LIMITS
        [property(pci,CFSTR("orchard,gp106-sizing-trial")) isEqual:marker] &&
#ifdef ORCHARD_PMU_WINDOW
        [property(pci,CFSTR("orchard,gp106-pmu-trial")) isEqual:marker] &&
#ifdef ORCHARD_BOARD_AUDIT
        [property(pci,CFSTR("orchard,gp106-audit-trial")) isEqual:marker] &&
#endif
#endif
#endif
#endif
#endif
#endif
#endif
#endif
        !property(pci,CFSTR("orchard,gp106-aperture-trial")) && !property(pci,CFSTR("orchard,gp106-id-trial"));
    IOObjectRelease(pci);
    return ok;
}

static QualificationReport snapshot(io_service_t s) {
    CFMutableDictionaryRef dict=NULL;
    if (!markedParent(s) || IORegistryEntryCreateCFProperties(s,&dict,NULL,0)!=KERN_SUCCESS) return Stop;
    return report(CFBridgingRelease(dict));
}
