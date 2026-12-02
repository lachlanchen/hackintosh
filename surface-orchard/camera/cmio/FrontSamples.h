#pragma once
#import <CoreMedia/CoreMedia.h>
#import <Foundation/Foundation.h>
#include "../include/OrchardFrontVideo.h"

@interface OrchardFrontSamples : NSObject
@property(nonatomic, readonly) CMVideoFormatDescriptionRef format;
// pts is the capture time on the host clock, not the time conversion finished.
- (CMSampleBufferRef)copySample:(const void *)frame length:(size_t)length
                         atTime:(CMTime)pts CF_RETURNS_RETAINED;
@end
