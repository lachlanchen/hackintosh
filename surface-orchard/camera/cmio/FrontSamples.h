#pragma once
#import <CoreMedia/CoreMedia.h>
#import <Foundation/Foundation.h>

// Input: one CIO2 640x480 frame. Output: one BGRA pixel per 2x2 Bayer cell.
enum { OCFrontWidth=640, OCFrontHeight=480, OCFrontStride=832,
       OCFrontBytes=OCFrontHeight*OCFrontStride, OCVideoWidth=320, OCVideoHeight=240 };

@interface OrchardFrontSamples : NSObject
@property(nonatomic, readonly) CMVideoFormatDescriptionRef format;
// pts is the capture time on the host clock, not the time conversion finished.
- (CMSampleBufferRef)copySample:(const void *)frame length:(size_t)length
                         atTime:(CMTime)pts CF_RETURNS_RETAINED;
@end
