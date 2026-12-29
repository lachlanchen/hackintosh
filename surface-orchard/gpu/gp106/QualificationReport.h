#pragma once
#import <Foundation/Foundation.h>
#ifdef ORCHARD_ENGINE_PATHS
#include "EngineReport.h"
#endif
#ifdef ORCHARD_BOOT_LIMITS
#include "BootLimits.h"
#endif
#ifdef ORCHARD_PMU_WINDOW
#include "PmuReport.h"
#endif
#ifdef ORCHARD_PMU_STATUS
#include "PmuStatus.h"
#endif

typedef enum {
    Stop, WaitingForIdentity, WaitingForMemory, Released, WaitingForSize,
    InitNeeded, UnknownEngines
#ifdef ORCHARD_BOARD_WINDOW
    , BoardBlocked, BoardChecked
#ifdef ORCHARD_BOARD_CAPTURE
    , BoardCopied
#endif
#ifdef ORCHARD_PMU_STATUS
    , PowerObserved
#endif
#ifdef ORCHARD_BOARD_AUDIT
    , UnusedRetired
#endif
#endif
} QualificationReport;

static bool exactNumber(id value, unsigned expected) {
    return [value isKindOfClass:NSNumber.class] &&
        CFGetTypeID((__bridge CFTypeRef)value)==CFNumberGetTypeID() &&
        !CFNumberIsFloatType((__bridge CFNumberRef)value) && [value isEqual:@(expected)];
}

// Read one registry snapshot. Partial evidence or a stale final result
// must not cause a request or be interpreted as a completed transaction.
#ifdef ORCHARD_BOARD_WINDOW
static QualificationReport inventoryReport(NSDictionary *d) {
#else
static QualificationReport report(NSDictionary *d) {
#endif
#ifdef ORCHARD_CAPACITY_ONLY
#ifdef ORCHARD_INVENTORY_ONLY
#ifdef ORCHARD_BOARD_WINDOW
#ifdef ORCHARD_BOARD_AUDIT
    if (![d[@"OrchardAperturePolicy"] isEqual:@"board-audit-v1"] || d[@"OrchardBoardStep"] ||
        d[@"OrchardBoardFault"] || d[@"OrchardBoardTransaction"] || d[@"OrchardBoardCleanup"])
        return Stop;
#elif defined(ORCHARD_PMU_WINDOW)
    if (![d[@"OrchardAperturePolicy"] isEqual:@"board-pmu-v1"]) return Stop;
#elif defined(ORCHARD_BOOT_LIMITS)
    if (![d[@"OrchardAperturePolicy"] isEqual:@"board-sizing-v1"]) return Stop;
#else
    if (![d[@"OrchardAperturePolicy"] isEqual:@"board-v1"]) return Stop;
#endif
#else
    if (![d[@"OrchardAperturePolicy"] isEqual:@"inventory-v1"]) return Stop;
#endif
    id mask=d[@"OrchardCopyMask"], unshared=d[@"OrchardUnsharedMask"];
    if (![d[@"OrchardCapacityState"] isEqual:@"size-confirmed-and-released"] &&
        (mask || unshared)) return Stop;
#else
    if (![d[@"OrchardAperturePolicy"] isEqual:@"capacity-v1"]) return Stop;
#endif
    id size=d[@"OrchardCapacityState"], nominal=d[@"OrchardVRAMMiB"], limit=d[@"OrchardAddressableMiB"];
    if (![d[@"OrchardTrainingMemoryState"] isEqual:@"training-memory-prepared-and-released"] &&
        (![size isEqual:@"awaiting-memory"] || nominal || limit)) return Stop;
#else
    if (![d[@"OrchardAperturePolicy"] isEqual:@"physical-v2"]) return Stop;
#endif
    id page=d[@"OrchardBAR0Check"];
    id state=d[@"OrchardApertureState"], memory=d[@"OrchardTrainingMemoryState"];
    id code=d[@"OrchardTrainingMemoryStatus"], command=d[@"OrchardPCICommand"];
    id d0=d[@"OrchardPCIDState"], boot=d[@"OrchardBoot0"];
    id issued=d[@"OrchardDecodeEnableIssued"], restored=d[@"OrchardDecodeRestored"];
#ifdef ORCHARD_BOARD_AUDIT
    const bool retired=[state isEqual:@"unused-and-retired"];
    if ((retired || [state isEqual:@"waiting-for-local-request"]) &&
        [memory isEqual:@"awaiting-identity"] &&
#else
    if ([state isEqual:@"waiting-for-local-request"] && [memory isEqual:@"awaiting-identity"] &&
#endif
        !page && !code && !command && !boot && !d0 && !issued && !restored)
        return WaitingForIdentity;
    if (![page isEqual:@"physical-confirmed"] ||
        ![state isEqual:@"GP106-identified"] || !exactNumber(boot,0x136000a1) ||
        !(exactNumber(command,0) || exactNumber(command,0x400)) || !exactNumber(d0,0) ||
        issued!=(__bridge id)kCFBooleanTrue || restored!=(__bridge id)kCFBooleanTrue)
        return Stop;
    if ([memory isEqual:@"waiting-for-local-request"] && !code) return WaitingForMemory;
#ifdef ORCHARD_CAPACITY_ONLY
    if ([memory isEqual:@"training-memory-prepared-and-released"] && exactNumber(code,0)) {
        if ([size isEqual:@"waiting-for-local-request"] && !nominal && !limit) return WaitingForSize;
#ifdef ORCHARD_INVENTORY_ONLY
        if (!nominal && !limit) {
            if ([size isEqual:@"init-needed-and-released"]) return InitNeeded;
            if ([size isEqual:@"unknown-table-and-released"]) return UnknownEngines;
        }
        if (![mask isKindOfClass:NSNumber.class] || ![unshared isKindOfClass:NSNumber.class])
            return Stop;
        unsigned present=[mask unsignedIntValue], alone=[unshared unsignedIntValue];
        if (!present || present>=16 || (alone&~present) ||
            !exactNumber(mask,present) || !exactNumber(unshared,alone)) return Stop;
#endif
        if ([size isEqual:@"size-confirmed-and-released"] && exactNumber(nominal,6144) &&
            (exactNumber(limit,6144) || exactNumber(limit,5760))) return Released;
    }
#else
    if ([memory isEqual:@"training-memory-prepared-and-released"] && exactNumber(code,0)) return Released;
#endif
    return Stop;
}

#ifdef ORCHARD_BOARD_WINDOW
static QualificationReport report(NSDictionary *d) {
    const QualificationReport prior=inventoryReport(d);
#ifdef ORCHARD_ENGINE_PATHS
#ifdef ORCHARD_POWER_DRAIN
#ifdef ORCHARD_DOMAIN_LEASE
#ifdef ORCHARD_HOST_SURVEY
    if (![d[@"OrchardDomainPolicy"] isEqual:@"direct-survey-v1"]) return Stop;
    id host=d[@"OrchardHostMapping"];
    if (prior==WaitingForIdentity || prior==WaitingForMemory) {
        if (host) return Stop;
    } else if (![host isEqual:@"twelve-direct-and-released"]) return Stop;
#else
    if (![d[@"OrchardDomainPolicy"] isEqual:@"direct-retain-v1"]) return Stop;
#endif
    id selected=d[@"OrchardMapperCheck"];
    if (prior==WaitingForIdentity || prior==WaitingForMemory) {
        if (selected) return Stop;
    } else if (![selected isEqual:@"private"] && ![selected isEqual:@"registered"]) return Stop;
#endif
    if (![d[@"OrchardPathPolicy"] isEqual:@"domains-v2"] ||
        ![d[@"OrchardPowerWindow"] isEqual:@"drain-v1"]) return Stop;
#else
    if (![d[@"OrchardPathPolicy"] isEqual:@"domains-v1"]) return Stop;
#endif
    id paths=d[@"OrchardEnginePaths"];
    if (prior==Released || prior==UnknownEngines) {
        if (![paths isKindOfClass:NSNumber.class]) return Stop;
        unsigned present=prior==Released ? [d[@"OrchardCopyMask"] unsignedIntValue] : 0;
        unsigned word=[paths unsignedIntValue];
        if (!exactNumber(paths,word) || !orchard_paths_valid(word,present)) return Stop;
    } else if (paths) return Stop;
#endif
    id state=d[@"OrchardBoardState"], version=d[@"OrchardBoardVersion"];
    id images=d[@"OrchardBoardImages"], preos=d[@"OrchardBoardPreOS"];
#ifdef ORCHARD_PMU_STATUS
#ifdef ORCHARD_PMU_SETTLE
    id trace=d[@"OrchardPmuTrace"];
    if (![d[@"OrchardLayoutPolicy"] isEqual:@ORCHARD_POWER_POLICY] ||
        ![d[@"OrchardBoardBudget"] isEqual:@ORCHARD_POWER_BUDGET] || version || images || preos ||
        (trace && !d[@"OrchardPmuStatus"]) ||
#else
    if (![d[@"OrchardLayoutPolicy"] isEqual:@"state-v11"] ||
        ![d[@"OrchardBoardBudget"] isEqual:@"one-status-v1"] || version || images || preos ||
#endif
        d[@"OrchardInitBlocks"] || d[@"OrchardCombinedBlocks"] || d[@"OrchardPmuResult"] ||
        d[@"OrchardPmuGeometry"] || d[@"OrchardBoardFingerprint"] || d[@"OrchardGP106BoardCopy"] ||
        d[@"OrchardLayoutRefusal"] || d[@"OrchardTrailerPower"]) return Stop;
    id status=d[@"OrchardPmuStatus"];
    if (status || [state isEqual:@"power-observed-and-released"]) {
        if (prior!=InitNeeded || ![state isEqual:@"power-observed-and-released"] ||
            ![status isKindOfClass:NSNumber.class]) return Stop;
        uint32_t word=[status unsignedIntValue];
#ifdef ORCHARD_PMU_SETTLE
        if (![trace isKindOfClass:NSNumber.class] || !exactNumber(trace,[trace unsignedIntValue]) ||
            !orchard_power_samples(word,[trace unsignedIntValue])) return Stop;
#endif
        return exactNumber(status,word) && orchard_power_reason(word) ? PowerObserved : Stop;
    }
    if (prior==InitNeeded) return [state isEqual:@"waiting-for-local-request"] ? InitNeeded : Stop;
#else
#ifdef ORCHARD_BOOT_LIMITS
    id init=d[@"OrchardInitBlocks"], both=d[@"OrchardCombinedBlocks"];
#ifdef ORCHARD_PMU_WINDOW
    id power=d[@"OrchardPmuResult"];
#endif
    if (prior==InitNeeded && [state isEqual:@"layout-checked-and-released"]) {
        const bool pre=preos==(__bridge id)kCFBooleanTrue;
        if (![init isKindOfClass:NSNumber.class] ||
            (pre ? ![both isKindOfClass:NSNumber.class] : both!=nil)) return Stop;
        const unsigned i=[init unsignedIntValue], b=[both unsignedIntValue];
        if (!exactNumber(init,i) || (pre && !exactNumber(both,b)) ||
            !orchard_boot_blocks(i,b,pre)) return Stop;
#ifdef ORCHARD_PMU_WINDOW
        if (![power isKindOfClass:NSNumber.class]) return Stop;
        const unsigned value=[power unsignedIntValue];
        if (!exactNumber(power,value) || !orchard_pmu_report(value,i,b,pre)) return Stop;
    } else if (init || both || power) return Stop;
#else
    } else if (init || both) return Stop;
#endif
#endif
    if (prior==InitNeeded && [state isEqual:@"layout-checked-and-released"]) {
        if (![version isKindOfClass:NSNumber.class] || ![images isKindOfClass:NSNumber.class] ||
            (preos!=(__bridge id)kCFBooleanTrue && preos!=(__bridge id)kCFBooleanFalse)) return Stop;
        unsigned v=[version unsignedIntValue], count=[images unsignedIntValue];
        return v && v!=UINT32_MAX && exactNumber(version,v) &&
               count && count<=8 && exactNumber(images,count) ? BoardChecked : Stop;
    }
    if (version || images || preos) return Stop;
#ifdef ORCHARD_BOARD_CAPTURE
    id fingerprint=d[@"OrchardBoardFingerprint"];
    if (fingerprint || [state isEqual:@"surface-image-and-released"]) {
        return prior==InitNeeded && [state isEqual:@"surface-image-and-released"] &&
            [d[@"OrchardLayoutPolicy"] isEqual:@"capture-v10"] &&
            [d[@"OrchardBoardBudget"] isEqual:@"two-passes-v1"] &&
            [fingerprint isKindOfClass:NSData.class] && [fingerprint length]==32 &&
            !d[@"OrchardGP106BoardCopy"] ? BoardCopied : Stop;
    }
#endif
    if (prior==InitNeeded) {
        if ([state isEqual:@"waiting-for-local-request"]) return InitNeeded;
        if ([state isEqual:@"shadowed-and-released"] || [state isEqual:@"no-header-and-released"] ||
            [state isEqual:@"unrecognized-and-released"]) return BoardBlocked;
        return Stop;
    }
#endif
    NSString *expected=prior==Released || prior==UnknownEngines ? @"not-applicable" : @"awaiting-inventory";
#ifdef ORCHARD_BOARD_AUDIT
    if (prior==WaitingForIdentity && [state isEqual:expected] &&
        [d[@"OrchardApertureState"] isEqual:@"unused-and-retired"])
        return UnusedRetired;
#endif
    return [state isEqual:expected] ? prior : Stop;
}
#endif
