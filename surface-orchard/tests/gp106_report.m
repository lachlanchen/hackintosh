#import "../gpu/gp106/QualificationReport.h"
#include <assert.h>

#ifdef ORCHARD_ENGINE_PATHS
#import <IOKit/IOCFUnserialize.h>
#if defined(ORCHARD_BOARD_CAPTURE) || defined(ORCHARD_PMU_STATUS)
#import <IOKit/IOCFSerialize.h>
#import "../gpu/gp106/CaptureVideo.h"

static void captureIdle(void) {
    NSDictionary *idle=@{@"OrchardBootPolicy":@"independent-video-v1",
        @"OrchardInfraredPolicy":@"passive-once-v1",@"OrchardCameraMapState":@"rgb-on-demand",
        @"FrontCaptureStatus":@"idle",@"RearCaptureStatus":@"idle",
        @"InfraredLightStatus":@"idle",@"InfraredIDStatus":@"idle",
        @"InfraredPatternStatus":@"locked",@"InfraredPreviewStatus":@"locked"};
    assert(captureVideoQuiet(idle,47,47));
    assert(!captureVideoQuiet(idle,47,48) && !captureVideoQuiet(idle,0,0));
    assert(!captureVideoQuiet(nil,47,47));
    for (NSString *key in idle) {
        NSMutableDictionary *p=[idle mutableCopy];
        [p removeObjectForKey:key];
        assert(!captureVideoQuiet(p,47,47));
        p[key]=@"streaming";
        assert(!captureVideoQuiet(p,47,47));
    }
    NSMutableDictionary *p=[idle mutableCopy];
    p[@"OrchardCameraMapState"]=@"rgb-ready";
    p[@"FrontCaptureStatus"]=@"stream stopped";
    assert(captureVideoQuiet(p,47,47));
    p[@"InfraredPreviewDeadlineUS"]=@0;
    assert(!captureVideoQuiet(p,47,47));
    [p removeObjectForKey:@"InfraredPreviewDeadlineUS"];
    p[@"InfraredLightStatus"]=@"white indicator GPIO cycled";
    assert(!captureVideoQuiet(p,47,47));
    p[@"InfraredIDStatus"]=@"OV7251 standby; SC_REG5 zero";
    p[@"InfraredPatternStatus"]=@"OV7251 vertical bars verified";
    p[@"InfraredPreviewStatus"]=@"armed";
    assert(!captureVideoQuiet(p,47,47));
#ifdef ORCHARD_PMU_STATUS
    p[@"InfraredPreviewStatus"]=@"expired";
    assert(captureVideoQuiet(p,47,47));
    p[@"FrontCaptureStatus"]=@"idle";
    assert(!captureVideoQuiet(p,47,47));
    p[@"FrontCaptureStatus"]=@"stream stopped";
    p[@"InfraredPreviewDeadlineUS"]=@1;
    assert(!captureVideoQuiet(p,47,47));
    [p removeObjectForKey:@"InfraredPreviewDeadlineUS"];
#endif
    p[@"InfraredPreviewStatus"]=@"passive exposure stopped";
    assert(captureVideoQuiet(p,47,47));
    p[@"OrchardCameraMapState"]=@"rgb-on-demand";
    assert(!captureVideoQuiet(p,47,47));
}

#endif
#ifdef ORCHARD_BOARD_CAPTURE
// The diagnostic property is much larger than the user's inline buffer.
// Exercise both IOKit encodings with the entire fixed-size window.
static void captureTransport(void) {
    const NSUInteger count=0x90000;
    NSMutableData *window=[NSMutableData dataWithLength:count];
    uint8_t *p=window.mutableBytes;
    for (NSUInteger i=0;i<count;++i) p[i]=(uint8_t)(i^(i>>8)^(i>>16));
    p[0]=0x55; p[1]=0xaa;
    for (int binary=0;binary<2;++binary) {
        NSData *encoded=CFBridgingRelease(IOCFSerialize((__bridge CFDataRef)window,
                                          binary ? kIOCFSerializeToBinary : 0));
        assert(encoded.length>count);
        id decoded=CFBridgingRelease(IOCFUnserializeWithSize(encoded.bytes,encoded.length,NULL,0,NULL));
        assert([decoded isKindOfClass:NSData.class] && [window isEqualToData:decoded]);
        p[count-1]^=1;
        assert(![window isEqualToData:decoded]);
        p[count-1]^=1;
    }
    puts("GP106 capture: IOKit decoded both full generated windows, including the final byte.");
}
#endif

// Exercise the installed IOKit number decoder, not just NSNumber literals.
static NSNumber *wireNumber(uint32_t value,unsigned bits,bool binary) {
    const uint32_t words[]={0xd3,0x84000000|bits,value,0};
    NSString *xml=[NSString stringWithFormat:@"<integer size=\"%u\">0x%x</integer>",bits,value];
    const char *data=binary ? (const char *)words : xml.UTF8String;
    size_t length=binary ? sizeof(words) : strlen(data)+1;
    id decoded=CFBridgingRelease(IOCFUnserializeWithSize(data,length,NULL,0,NULL));
    assert([decoded isKindOfClass:NSNumber.class]);
    return decoded;
}

static void transport(NSMutableDictionary *d,NSString *key,uint32_t value,QualificationReport wanted) {
    assert(value>INT32_MAX);
    for (int binary=0;binary<2;++binary) {
        d[key]=wireNumber(value,32,binary);
        assert([d[key] longLongValue]<0 && report(d)==Stop);
        d[key]=wireNumber(value,ORCHARD_WORD_PROPERTY_BITS,binary);
        assert(exactNumber(d[key],value) && report(d)==wanted);
    }
}
#endif

#ifdef ORCHARD_BOARD_WINDOW
static void boardReports(NSDictionary *prior) {
    NSMutableDictionary *d=prior.mutableCopy;
#ifdef ORCHARD_PMU_STATUS
    captureIdle();
    d[@"OrchardPmuStatus"]=@0x60040000;
    assert(report(d)==Stop);
    d[@"OrchardBoardState"]=@"power-observed-and-released";
#ifdef ORCHARD_PMU_LIMITS
    for (int binary=0;binary<2;++binary) for (unsigned i=1;i<=OrchardHaltOther;++i) {
        if (i==OrchardHaltFlag) continue;
        const unsigned word=0x60000000|(i<<18)|(orchard_power_capacity(i) ? 513 : 0);
#else
    for (int binary=0;binary<2;++binary) for (unsigned i=1;i<=OrchardQuiet;++i) {
        const unsigned word=0x60000000|(i<<18)|(i==OrchardQuiet ? 513 : 0);
#endif
        d[@"OrchardPmuStatus"]=wireNumber(word,32,binary);
#ifdef ORCHARD_PMU_SETTLE
        [d removeObjectForKey:@"OrchardPmuTrace"];
        assert(report(d)==Stop);
        unsigned trace=ORCHARD_TRACE_TAG|i|(orchard_scrubbing(i) ? (i<<4)|(10000<<8) : 0);
#ifdef ORCHARD_PMU_LINES
        if (i==OrchardHaltClear) {
            d[@"OrchardPmuTrace"]=@(trace);
            assert(report(d)==Stop);
            trace|=OrchardLinesChecked;
            for (unsigned flags=0;flags<4;++flags) {
                d[@"OrchardPmuTrace"]=wireNumber(trace|(flags<<26),32,binary);
                assert(report(d)==PowerObserved);
            }
        } else {
            d[@"OrchardPmuTrace"]=@(trace|OrchardLocalMask);
            assert(report(d)==Stop);
        }
#endif
        for (id bad in @[@YES, @(trace*1.0), @(trace+0x100000000ULL), @(trace^0x10000000)]) {
            d[@"OrchardPmuTrace"]=bad;
            assert(report(d)==Stop);
        }
        d[@"OrchardPmuTrace"]=wireNumber(trace,32,binary);
        NSMutableDictionary *old=d.mutableCopy;
        old[@"OrchardLayoutPolicy"]=@"state-v11";
        old[@"OrchardBoardBudget"]=@"one-status-v1";
        assert(report(old)==Stop);
#ifdef ORCHARD_PMU_LIMITS
        old[@"OrchardLayoutPolicy"]=@"state-v12";
        old[@"OrchardBoardBudget"]=@"one-settle-v1";
        old[@"OrchardPmuTrace"]=@(trace^0x0c000000);
        assert(report(old)==Stop);
        old=d.mutableCopy;
        old[@"OrchardPmuTrace"]=@(trace^0x20000000);
        assert(report(old)==Stop);
#endif
#endif
        assert(report(d)==PowerObserved);
    }
    for (NSString *key in d.allKeys) {
        NSMutableDictionary *changed=d.mutableCopy;
        [changed removeObjectForKey:key];
        assert(report(changed)==Stop);
    }
    for (NSString *key in @[@"OrchardGP106BoardCopy",@"OrchardBoardFault",@"OrchardPmuResult",
                             @"OrchardPmuGeometry",@"OrchardBoardVersion",@"OrchardBoardFingerprint"]) {
        d[key]=@0;
        assert(report(d)==Stop);
        [d removeObjectForKey:key];
    }
    for (id bad in @[@NO,@0,@0x60040001,@"0x60040000",@0x160040000ULL,@(0x60040000*1.0)]) {
        d[@"OrchardPmuStatus"]=bad;
        assert(report(d)==Stop);
    }
#else
#ifdef ORCHARD_BOARD_CAPTURE
    captureIdle();
    captureTransport();
    d[@"OrchardLayoutPolicy"]=@"capture-v10";
    d[@"OrchardBoardBudget"]=@"two-passes-v1";
    d[@"OrchardBoardState"]=@"surface-image-and-released";
    assert(report(d)==Stop);
    d[@"OrchardBoardFingerprint"]=[NSMutableData dataWithLength:31];
    assert(report(d)==Stop);
    d[@"OrchardBoardFingerprint"]=[NSMutableData dataWithLength:32];
    assert(report(d)==BoardCopied);
    for (NSString *key in @[@"OrchardLayoutPolicy",@"OrchardBoardBudget",@"OrchardBoardState",
                            @"OrchardGP106BoardCopy",@"OrchardBoardFault",@"OrchardDecodeRestored"]) {
        NSMutableDictionary *changed=d.mutableCopy;
        changed[key]=@NO;
        assert(report(changed)==Stop);
    }
    d=prior.mutableCopy;
#endif
    NSArray *fields=@[@"OrchardBoardImages",@"OrchardBoardVersion",@"OrchardBoardPreOS"];
#ifdef ORCHARD_BOOT_LIMITS
    fields=[fields arrayByAddingObjectsFromArray:@[@"OrchardInitBlocks",@"OrchardCombinedBlocks"]];
#ifdef ORCHARD_PMU_WINDOW
    fields=[fields arrayByAddingObject:@"OrchardPmuResult"];
#endif
#endif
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
#ifdef ORCHARD_BOOT_LIMITS
    assert(report(d)==Stop);
    d[@"OrchardInitBlocks"]=@0x00040009;
    d[@"OrchardCombinedBlocks"]=@0x00140009;
    assert(report(d)==Stop);
    [d removeObjectForKey:@"OrchardCombinedBlocks"];
#ifdef ORCHARD_PMU_WINDOW
    assert(report(d)==Stop);
    d[@"OrchardPmuResult"]=@0x40040009;
#endif
#endif
    assert(report(d)==BoardChecked);
#ifdef ORCHARD_ENGINE_PATHS
    transport(d,@"OrchardBoardVersion",0x86061234,BoardChecked);
#endif
    d[@"OrchardBoardPreOS"]=@YES;
#ifdef ORCHARD_BOOT_LIMITS
    assert(report(d)==Stop);
    for (id bad in @[@0x00030009,@0x00140008,@0x01010009,@0x00140101,@YES,@0x100040009ULL]) {
        d[@"OrchardCombinedBlocks"]=bad;
        assert(report(d)==Stop);
    }
    d[@"OrchardCombinedBlocks"]=@0x01000100;
#ifdef ORCHARD_PMU_WINDOW
    assert(report(d)==Stop); // a fit for DEVINIT need not fit PRE_OS
    for (id bad in @[@YES,@0x00000000,@0x10000001,@0x20010000,@0x30000000,@0x40000000,
                     @0x410000ff,@0x40ff0100,@0x31000100,@0x42000100,@0x41000200,@0x50000000]) {
        d[@"OrchardPmuResult"]=bad;
        assert(report(d)==Stop);
    }
    for (int binary=0;binary<2;++binary) {
        const unsigned words[]={0x10000000,0x20000000,0x30ff0100,0x310000ff,0x41000100,0x41ff01ff};
        for (unsigned j=0;j<sizeof(words)/sizeof(words[0]);++j) {
            d[@"OrchardPmuResult"]=wireNumber(words[j],32,binary);
            assert(report(d)==BoardChecked);
        }
    }
#endif
    assert(report(d)==BoardChecked);
    for (id bad in @[@0x00010008,@0x00080000,@0x01010009,@0x00140101,@YES,@0x100040009ULL]) {
        d[@"OrchardInitBlocks"]=bad;
        assert(report(d)==Stop);
    }
    for (int binary=0;binary<2;++binary) {
        d[@"OrchardInitBlocks"]=wireNumber(0x00040009,32,binary);
        d[@"OrchardCombinedBlocks"]=wireNumber(0x00140009,32,binary);
        assert(report(d)==BoardChecked);
    }
    d[@"OrchardAperturePolicy"]=@"board-v1";
    assert(report(d)==Stop);
    d[@"OrchardAperturePolicy"]=@"board-sizing-v1";
#ifdef ORCHARD_PMU_WINDOW
    assert(report(d)==Stop);
    d[@"OrchardAperturePolicy"]=@"board-pmu-v1";
#ifdef ORCHARD_BOARD_AUDIT
    assert(report(d)==Stop);
    d[@"OrchardAperturePolicy"]=@"board-audit-v1";
    for (NSString *name in @[@"OrchardBoardStep",@"OrchardBoardFault",
                              @"OrchardBoardTransaction",@"OrchardBoardCleanup"]) {
        d[name]=@"postconditions-observed";
        assert(report(d)==Stop);
        [d removeObjectForKey:name];
    }
#endif
#endif
#endif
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
#endif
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
#ifdef ORCHARD_BOOT_LIMITS
        d[@"OrchardAperturePolicy"]=@"board-sizing-v1";
#ifdef ORCHARD_PMU_WINDOW
        assert(report(d)==Stop);
        d[@"OrchardAperturePolicy"]=@"board-pmu-v1";
#ifdef ORCHARD_BOARD_AUDIT
        assert(report(d)==Stop);
        d[@"OrchardAperturePolicy"]=@"board-audit-v1";
#ifdef ORCHARD_PMU_STATUS
#ifdef ORCHARD_PMU_SETTLE
        d[@"OrchardLayoutPolicy"]=@ORCHARD_POWER_POLICY;
        d[@"OrchardBoardBudget"]=@ORCHARD_POWER_BUDGET;
#else
        d[@"OrchardLayoutPolicy"]=@"state-v11";
        d[@"OrchardBoardBudget"]=@"one-status-v1";
#endif
#endif
#endif
#endif
#endif
#ifdef ORCHARD_ENGINE_PATHS
        assert(report(d)==Stop);
        d[@"OrchardPathPolicy"]=@"domains-v1";
#ifdef ORCHARD_POWER_DRAIN
        assert(report(d)==Stop);
        d[@"OrchardPowerWindow"]=@"drain-v1";
        assert(report(d)==Stop);
        d[@"OrchardPathPolicy"]=@"domains-v2";
#ifdef ORCHARD_DOMAIN_LEASE
        assert(report(d)==Stop);
        d[@"OrchardDomainPolicy"]=@"direct-retain-v1";
#ifdef ORCHARD_HOST_SURVEY
        assert(report(d)==Stop);
        d[@"OrchardDomainPolicy"]=@"direct-survey-v1";
        d[@"OrchardHostMapping"]=@"twelve-direct-and-released";
        assert(report(d)==Stop);
        [d removeObjectForKey:@"OrchardHostMapping"];
#endif
        d[@"OrchardMapperCheck"]=@"private";
        assert(report(d)==Stop);
        [d removeObjectForKey:@"OrchardMapperCheck"];
#endif
#endif
#endif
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
#ifdef ORCHARD_BOARD_AUDIT
        d[@"OrchardApertureState"]=@"unused-and-retired";
        assert(report(d)==UnusedRetired);
        for (NSString *key in d.allKeys) {
            id saved=d[key];
            [d removeObjectForKey:key];
            assert(report(d)==Stop);
            d[key]=saved;
        }
        for (NSString *key in @[@"OrchardBoot0",@"OrchardDecodeRestored",@"OrchardBAR0Check",
                @"OrchardPCICommand",@"OrchardPCIDState",@"OrchardDecodeEnableIssued",
                @"OrchardBoardVersion",@"OrchardBoardImages",@"OrchardBoardPreOS",
                @"OrchardBoardStep",@"OrchardBoardFault",@"OrchardBoardTransaction",@"OrchardBoardCleanup",
                @"OrchardTrainingMemoryStatus",@"OrchardHostMapping",@"OrchardMapperCheck",
                @"OrchardInitBlocks",@"OrchardCombinedBlocks",@"OrchardPmuResult",
                @"OrchardCopyMask",@"OrchardUnsharedMask",@"OrchardVRAMMiB",
                @"OrchardAddressableMiB",@"OrchardEnginePaths"]) {
            d[key]=@0;
            assert(report(d)==Stop);
            [d removeObjectForKey:key];
        }
        d[@"OrchardApertureState"]=@"waiting-for-local-request";
        assert(report(d)==WaitingForIdentity);
#endif
#ifdef ORCHARD_POWER_DRAIN
        [d removeObjectForKey:@"OrchardPowerWindow"];
        assert(report(d)==Stop);
        d[@"OrchardPowerWindow"]=@1;
        assert(report(d)==Stop);
        d[@"OrchardPowerWindow"]=@"drain-v1";
        assert(report(d)==WaitingForIdentity);
#endif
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
#ifdef ORCHARD_DOMAIN_LEASE
        assert(report(d)==Stop);
        d[@"OrchardMapperCheck"]=@"inactive";
        assert(report(d)==Stop);
        d[@"OrchardMapperCheck"]=@"registered";
#ifdef ORCHARD_HOST_SURVEY
        assert(report(d)==Stop);
        d[@"OrchardHostMapping"]=@"release-unconfirmed";
        assert(report(d)==Stop);
        d[@"OrchardHostMapping"]=@"twelve-direct-and-released";
        d[@"OrchardDomainPolicy"]=@"direct-retain-v1";
        assert(report(d)==Stop);
        d[@"OrchardDomainPolicy"]=@"direct-survey-v1";
#endif
        assert(report(d)==WaitingForSize);
        d[@"OrchardMapperCheck"]=@"private";
#endif
        assert(report(d)==WaitingForSize);
#ifdef ORCHARD_INVENTORY_ONLY
        for (NSString *state in @[@"init-needed-and-released",@"unknown-table-and-released"]) {
            d[@"OrchardCapacityState"]=state;
#ifdef ORCHARD_BOARD_WINDOW
            assert(report(d)==Stop);
            d[@"OrchardBoardState"]=[state hasPrefix:@"init-"] ? @"waiting-for-local-request" : @"not-applicable";
            if ([state hasPrefix:@"init-"]) boardReports(d);
#ifdef ORCHARD_ENGINE_PATHS
            if ([state hasPrefix:@"unknown-"]) {
                assert(report(d)==Stop);
                d[@"OrchardEnginePaths"]=@0xa1000000;
                assert(report(d)==UnknownEngines);
                d[@"OrchardEnginePaths"]=@0xa1100000;
            }
#endif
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
#ifdef ORCHARD_ENGINE_PATHS
        assert(report(d)==Stop);
        [d removeObjectForKey:@"OrchardEnginePaths"];
#endif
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
#ifdef ORCHARD_ENGINE_PATHS
        d[@"OrchardEnginePaths"]=@0xa1100000;
#endif
        for (unsigned mask=0;mask<=16;++mask) for (unsigned alone=0;alone<=16;++alone) {
            d[@"OrchardCopyMask"]=@(mask);
            d[@"OrchardUnsharedMask"]=@(alone);
            assert(report(d)==(mask && mask<16 && !(alone&~mask) ? Released : Stop));
        }
        d[@"OrchardCopyMask"]=@4;
        d[@"OrchardUnsharedMask"]=@4;
#ifdef ORCHARD_ENGINE_PATHS
        for (id bad in @[@0xa1000000,@0xa1100008,@0xa1100040,@0xa1900000,@0xa1100800,
                         @0xa2100444,@0x1a1100444,@(0xa1100444*1.0)]) {
            d[@"OrchardEnginePaths"]=bad;
            assert(report(d)==Stop);
        }
        transport(d,@"OrchardEnginePaths",0xa1ffa444,Released);
        puts("GP106 reports: signed and preserved high bits via IOKit XML and binary.");
#endif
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
