#pragma once
#import "FrontSamples.h"
#include "../include/FrontVideoBurst.h"
#include "../include/FrontContinuous.h"
#import <IOKit/IOKitLib.h>

// Registry inspection and opening the connection must not power the camera.
@protocol OCFrameInput
- (BOOL)available;
// Zero retains the original half-frame-per-second schedule.
- (unsigned)videoRate;
- (IOReturn)open;
- (IOReturn)readPacket:(OCFrontPacket *)packet length:(size_t *)length;
- (IOReturn)readBurst:(OCFrontBurst *)burst length:(size_t *)length;
- (void)close;
@end
@interface OrchardFrontInput : NSObject <OCFrameInput>
@end
