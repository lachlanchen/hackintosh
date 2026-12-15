#pragma once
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
#ifdef ORCHARD_BOARD_WINDOW
        [property(pci,CFSTR("orchard,gp106-board-trial")) isEqual:marker] &&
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
