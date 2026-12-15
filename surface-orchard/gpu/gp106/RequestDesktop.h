#pragma once
#include "RequestBoot.h"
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
