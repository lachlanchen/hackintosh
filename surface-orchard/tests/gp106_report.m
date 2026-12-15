#import "../gpu/gp106/QualificationReport.h"
#include <assert.h>

#ifdef ORCHARD_BOARD_WINDOW
static void boardReports(NSDictionary *prior) {
    NSMutableDictionary *d=prior.mutableCopy;
    NSArray *fields=@[@"OrchardBoardImages",@"OrchardBoardVersion",@"OrchardBoardPreOS"];
    for (NSString *state in @[@"checking",@"blocked",@"read-not-confirmed",@"not-applicable",
                               @"awaiting-inventory",@"allocation-failed",@""]) {
        d[@"OrchardBoardState"]=state;
        assert(report(d)==Stop);
    }
    for (NSString *state in @[@"shadowed-and-released",@"no-header-and-released",
                               @"unrecognized-and-released",@"waiting-for-local-request"]) {
        d[@"OrchardBoardState"]=state;
        assert(report(d)==([state hasPrefix:@"waiting-"] ? InitNeeded : BoardBlocked));
        for (NSString *field in fields) {
            d[field]=@0;
            assert(report(d)==Stop);
            [d removeObjectForKey:field];
        }
    }
    d[@"OrchardBoardState"]=@"layout-checked-and-released";
    assert(report(d)==Stop);
    d[@"OrchardBoardImages"]=@8;
    d[@"OrchardBoardVersion"]=@0xf0000000;
    assert(report(d)==Stop);
    d[@"OrchardBoardPreOS"]=@NO;
    assert(report(d)==BoardChecked);
    d[@"OrchardBoardPreOS"]=@YES;
    for (NSString *key in d.allKeys) {
        id saved=d[key];
        [d removeObjectForKey:key];
        assert(report(d)==Stop);
        d[key]=saved;
    }
    for (NSString *key in fields) {
        id saved=d[key];
        for (id bad in @[@0.0,@0,@(UINT32_MAX),@0x100000001ULL,@(-1),NSNull.null,@"1"]) {
            d[key]=bad;
            assert(report(d)==Stop);
        }
        d[key]=saved;
    }
    d[@"OrchardBoardPreOS"]=@1;
    assert(report(d)==Stop);
    d[@"OrchardBoardPreOS"]=@YES;
    for (id bad in @[@9,@YES,@1.0]) {
        d[@"OrchardBoardImages"]=bad;
        assert(report(d)==Stop);
    }
    d[@"OrchardBoardImages"]=@1;
    assert(report(d)==BoardChecked);
    d[@"OrchardCapacityState"]=@"unknown-table-and-released";
    assert(report(d)==Stop);
}
#endif

int main(void) {
    @autoreleasepool {
        NSMutableDictionary *d=[@{@"OrchardApertureState":@"waiting-for-local-request",
                                     @"OrchardTrainingMemoryState":@"awaiting-identity"} mutableCopy];
        assert(report(d)==Stop);
        d[@"OrchardAperturePolicy"]=@"physical-v2";
#ifdef ORCHARD_CAPACITY_ONLY
        assert(report(d)==Stop);
        d[@"OrchardAperturePolicy"]=@"capacity-v1";
#ifdef ORCHARD_INVENTORY_ONLY
        d[@"OrchardCapacityState"]=@"awaiting-memory";
        assert(report(d)==Stop);
        [d removeObjectForKey:@"OrchardCapacityState"];
        d[@"OrchardAperturePolicy"]=@"inventory-v1";
#ifdef ORCHARD_BOARD_WINDOW
        d[@"OrchardCapacityState"]=@"awaiting-memory";
        d[@"OrchardBoardState"]=@"awaiting-inventory";
        assert(report(d)==Stop);
        d[@"OrchardAperturePolicy"]=@"board-v1";
        d[@"OrchardBoardState"]=@"waiting-for-local-request";
        assert(report(d)==Stop);
        d[@"OrchardBoardState"]=@"awaiting-inventory";
        [d removeObjectForKey:@"OrchardCapacityState"];
#endif
#endif
        assert(report(d)==Stop);
        d[@"OrchardCapacityState"]=@"awaiting-memory";
        d[@"OrchardVRAMMiB"]=@6144;
        assert(report(d)==Stop);
        [d removeObjectForKey:@"OrchardVRAMMiB"];
#endif
        assert(report(d)==WaitingForIdentity);
        d[@"OrchardBAR0Check"]=@"physical-confirmed";
        assert(report(d)==Stop);
        [d removeObjectForKey:@"OrchardBAR0Check"];
        d[@"OrchardBoot0"]=@0x136000a1;
        assert(report(d)==Stop);
        [d addEntriesFromDictionary:@{@"OrchardApertureState":@"GP106-identified",
                                      @"OrchardTrainingMemoryState":@"waiting-for-local-request",
                                      @"OrchardPCICommand":@0,@"OrchardPCIDState":@0,
                                      @"OrchardDecodeEnableIssued":@YES,@"OrchardDecodeRestored":@YES}];
        assert(report(d)==Stop);
        d[@"OrchardBAR0Check"]=@"unmap-failed";
        assert(report(d)==Stop);
        d[@"OrchardBAR0Check"]=@"physical-confirmed";
        assert(report(d)==WaitingForMemory);
        d[@"OrchardPCICommand"]=@0x400;
        assert(report(d)==WaitingForMemory);
        d[@"OrchardTrainingMemoryStatus"]=@0;
        assert(report(d)==Stop);
        d[@"OrchardTrainingMemoryState"]=@"training-memory-prepared-and-released";
#ifdef ORCHARD_CAPACITY_ONLY
        assert(report(d)==Stop);
        d[@"OrchardCapacityState"]=@"waiting-for-local-request";
        assert(report(d)==WaitingForSize);
#ifdef ORCHARD_INVENTORY_ONLY
        for (NSString *state in @[@"init-needed-and-released",@"unknown-table-and-released"]) {
            d[@"OrchardCapacityState"]=state;
#ifdef ORCHARD_BOARD_WINDOW
            assert(report(d)==Stop);
            d[@"OrchardBoardState"]=[state hasPrefix:@"init-"] ? @"waiting-for-local-request" : @"not-applicable";
            if ([state hasPrefix:@"init-"]) boardReports(d);
#endif
            assert(report(d)==([state hasPrefix:@"init-"] ? InitNeeded : UnknownEngines));
            for (NSString *field in @[@"OrchardVRAMMiB",@"OrchardAddressableMiB",
                                     @"OrchardCopyMask",@"OrchardUnsharedMask"]) {
                d[field]=@0;
                assert(report(d)==Stop);
                [d removeObjectForKey:field];
            }
        }
        d[@"OrchardCapacityState"]=@"waiting-for-local-request";
#ifdef ORCHARD_BOARD_WINDOW
        assert(report(d)==Stop);
        d[@"OrchardBoardState"]=@"awaiting-inventory";
        assert(report(d)==WaitingForSize);
#endif
        d[@"OrchardCopyMask"]=@4;
        assert(report(d)==Stop);
        [d removeObjectForKey:@"OrchardCopyMask"];
#endif
        d[@"OrchardVRAMMiB"]=@6144;
        assert(report(d)==Stop);
        d[@"OrchardCapacityState"]=@"size-confirmed-and-released";
        assert(report(d)==Stop);
        d[@"OrchardAddressableMiB"]=@5760;
#ifdef ORCHARD_BOARD_WINDOW
        d[@"OrchardBoardState"]=@"not-applicable";
#endif
#ifdef ORCHARD_INVENTORY_ONLY
        assert(report(d)==Stop);
        for (unsigned mask=0;mask<=16;++mask) for (unsigned alone=0;alone<=16;++alone) {
            d[@"OrchardCopyMask"]=@(mask);
            d[@"OrchardUnsharedMask"]=@(alone);
            assert(report(d)==(mask && mask<16 && !(alone&~mask) ? Released : Stop));
        }
        d[@"OrchardCopyMask"]=@4;
        d[@"OrchardUnsharedMask"]=@4;
#endif
        assert(report(d)==Released);
        d[@"OrchardAddressableMiB"]=@6144;
#endif
        assert(report(d)==Released);
        for (NSString *key in d.allKeys) {
            id saved=d[key];
            [d removeObjectForKey:key];
            assert(report(d)==Stop);
            for (id bad in @[@0.0,@NO,@1,@"1",@(-1),@0x136000a0,NSNull.null]) {
                d[key]=bad;
                assert(report(d)==Stop);
            }
            d[key]=saved;
        }
        assert(report(d)==Released);
        puts("PASS: exact staged reports, stale, missing, mistyped and incomplete evidence.");
    }
}
