// SPDX-License-Identifier: MIT
#pragma once
#import <Foundation/Foundation.h>

// Accept only the terminal IR states supported by the attended reader.
// A closed colour stream alone does not rule out a pending passive exposure.
static inline bool captureVideoQuiet(NSDictionary *p,uint64_t expected,uint64_t observed) {
    if (!expected || expected!=observed || ![p isKindOfClass:NSDictionary.class] ||
        ![p[@"OrchardBootPolicy"] isEqual:@"independent-video-v1"] ||
        ![p[@"OrchardInfraredPolicy"] isEqual:@"passive-once-v1"] ||
        p[@"InfraredPreviewDeadlineUS"]) return false;
    bool ready=[p[@"OrchardCameraMapState"] isEqual:@"rgb-ready"];
    if (!ready && ![p[@"OrchardCameraMapState"] isEqual:@"rgb-on-demand"]) return false;
    for (NSString *key in @[@"FrontCaptureStatus",@"RearCaptureStatus"]) {
        if (![p[key] isEqual:@"idle"] && ![p[key] isEqual:@"stream stopped"]) return false;
    }
    return ([p[@"InfraredLightStatus"] isEqual:@"idle"] &&
            [p[@"InfraredIDStatus"] isEqual:@"idle"] &&
            [p[@"InfraredPatternStatus"] isEqual:@"locked"] &&
            [p[@"InfraredPreviewStatus"] isEqual:@"locked"]) ||
           (ready && [p[@"InfraredLightStatus"] isEqual:@"white indicator GPIO cycled"] &&
            [p[@"InfraredIDStatus"] isEqual:@"OV7251 standby; SC_REG5 zero"] &&
            [p[@"InfraredPatternStatus"] isEqual:@"OV7251 vertical bars verified"] &&
            ([p[@"InfraredPreviewStatus"] isEqual:@"passive exposure stopped"]
#ifdef ORCHARD_PMU_STATUS
             || ([p[@"InfraredPreviewStatus"] isEqual:@"expired"] &&
                 ([p[@"FrontCaptureStatus"] isEqual:@"stream stopped"] ||
                  [p[@"RearCaptureStatus"] isEqual:@"stream stopped"]))
#endif
            ));
}
