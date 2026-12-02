#pragma once
#import "FrontSamples.h"
#import <IOKit/IOKitLib.h>

// Registry inspection and opening the connection must not power the camera.
@protocol OCFrameInput
- (BOOL)available;
- (IOReturn)open;
- (IOReturn)readPacket:(OCFrontPacket *)packet length:(size_t *)length;
- (void)close;
@end
@interface OrchardFrontInput : NSObject <OCFrameInput>
@end
