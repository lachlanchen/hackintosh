#pragma once
#import "FrontSamples.h"
#include "../include/FrontVideoBurst.h"
#include "../include/FrontContinuous.h"
#import <IOKit/IOKitLib.h>

// Registry inspection and opening the connection must not power the camera.
@protocol OCSceneSource <NSObject>
- (BOOL)available;
// Zero retains the original half-frame-per-second schedule.
- (unsigned)videoRate;
- (IOReturn)open;
- (void)close;
@end
@protocol OCFrameInput <OCSceneSource>
- (IOReturn)readPacket:(OCFrontPacket *)packet length:(size_t *)length;
- (IOReturn)readBurst:(OCFrontBurst *)burst length:(size_t *)length;
@end
@protocol OCRearFrameInput <OCSceneSource>
- (IOReturn)readRearPacket:(OCRearPacket *)packet length:(size_t *)length;
@end
BOOL OCRearSourceSupported(id abi,id rate,id packed,id pattern);
@interface OrchardSceneInput : NSObject <OCSceneSource>
@end
@interface OrchardFrontInput : OrchardSceneInput <OCFrameInput>
@end
@interface OrchardRearInput : OrchardSceneInput <OCRearFrameInput>
@end
