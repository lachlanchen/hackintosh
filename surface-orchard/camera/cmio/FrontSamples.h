#pragma once
#import <CoreMedia/CoreMedia.h>
#import <Foundation/Foundation.h>
#include "../include/OrchardFrontVideo.h"
#include "../include/OrchardRearVideo.h"

// Downstream clients can retain several IOSurfaces while encoding. This is
// an allocation ceiling, not a queue: a delivered sample is always current.
enum { OCColorSurfaceLimit=6 };

@interface OrchardFrontSamples : NSObject
- (instancetype)initForRear:(BOOL)rear;
- (instancetype)initForInfrared;
@property(nonatomic, readonly) CMVideoFormatDescriptionRef format;
@property(nonatomic) BOOL enhanced;
@property(nonatomic) BOOL mirrored;
- (void)resetBalance;
// pts is the capture time on the host clock, not the time conversion finished.
- (CMSampleBufferRef)copySample:(const void *)frame length:(size_t)length
                         atTime:(CMTime)pts CF_RETURNS_RETAINED;
@end
