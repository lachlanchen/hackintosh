#pragma once
#import <Foundation/Foundation.h>

typedef enum {
    Stop, WaitingForIdentity, WaitingForMemory, Released
} QualificationReport;

static bool exactNumber(id value, unsigned expected) {
    return [value isKindOfClass:NSNumber.class] &&
        CFGetTypeID((__bridge CFTypeRef)value)==CFNumberGetTypeID() &&
        !CFNumberIsFloatType((__bridge CFNumberRef)value) && [value isEqual:@(expected)];
}

// Read one registry snapshot. Partial evidence or a stale final result
// must not cause a request or be interpreted as a completed transaction.
static QualificationReport report(NSDictionary *d) {
    if (![d[@"OrchardAperturePolicy"] isEqual:@"physical-v2"]) return Stop;
    id page=d[@"OrchardBAR0Check"];
    id state=d[@"OrchardApertureState"], memory=d[@"OrchardTrainingMemoryState"];
    id code=d[@"OrchardTrainingMemoryStatus"], command=d[@"OrchardPCICommand"];
    id d0=d[@"OrchardPCIDState"], boot=d[@"OrchardBoot0"];
    id issued=d[@"OrchardDecodeEnableIssued"], restored=d[@"OrchardDecodeRestored"];
    if ([state isEqual:@"waiting-for-local-request"] && [memory isEqual:@"awaiting-identity"] &&
        !page && !code && !command && !boot && !d0 && !issued && !restored)
        return WaitingForIdentity;
    if (![page isEqual:@"physical-confirmed"] ||
        ![state isEqual:@"GP106-identified"] || !exactNumber(boot,0x136000a1) ||
        !(exactNumber(command,0) || exactNumber(command,0x400)) || !exactNumber(d0,0) ||
        issued!=(__bridge id)kCFBooleanTrue || restored!=(__bridge id)kCFBooleanTrue)
        return Stop;
    if ([memory isEqual:@"waiting-for-local-request"] && !code) return WaitingForMemory;
    if ([memory isEqual:@"training-memory-prepared-and-released"] && exactNumber(code,0)) return Released;
    return Stop;
}
