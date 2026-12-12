#import "FrontSamples.h"
#import "oc_isp.h"
#import <CoreVideo/CoreVideo.h>
#include <string.h>

@implementation OrchardFrontSamples {
    CVPixelBufferPoolRef _pool;
    CMVideoFormatDescriptionRef _format;
    NSDictionary *_limits;
    oc_isp_params _isp;
}
- (instancetype)init {
    if (!(self=[super init])) return nil;
    oc_isp_defaults(&_isp);
    NSDictionary *attrs=@{(id)kCVPixelBufferWidthKey:@(OCVideoWidth),
                          (id)kCVPixelBufferHeightKey:@(OCVideoHeight),
                          (id)kCVPixelBufferPixelFormatTypeKey:@(kCVPixelFormatType_32BGRA),
                          (id)kCVPixelBufferIOSurfacePropertiesKey:@{}};
    _limits=@{(id)kCVPixelBufferPoolAllocationThresholdKey:@3};
    if (CVPixelBufferPoolCreate(NULL,NULL,(__bridge CFDictionaryRef)attrs,&_pool)!=kCVReturnSuccess)
        return nil;
    if (CMVideoFormatDescriptionCreate(NULL,kCVPixelFormatType_32BGRA,OCVideoWidth,OCVideoHeight,
                                       NULL,&_format)!=noErr) return nil;
    return self;
}
- (CMVideoFormatDescriptionRef)format { return _format; }
- (void)dealloc { if (_format) CFRelease(_format); if (_pool) CVPixelBufferPoolRelease(_pool); }
- (CMSampleBufferRef)copySample:(const void *)frame length:(size_t)length atTime:(CMTime)pts {
    if (!frame || length!=OCFrontBytes || !CMTIME_IS_NUMERIC(pts) || pts.value<0) return NULL;
    CVPixelBufferRef pixel=NULL;
    if (CVPixelBufferPoolCreatePixelBufferWithAuxAttributes(NULL,_pool,(__bridge CFDictionaryRef)_limits,
                                                           &pixel)!=kCVReturnSuccess) return NULL;
    CMSampleBufferRef sample=NULL;
    if (CVPixelBufferLockBaseAddress(pixel,0)==kCVReturnSuccess) {
        size_t stride=CVPixelBufferGetBytesPerRow(pixel);
        void *base=CVPixelBufferGetBaseAddress(pixel);
        bool ok=base && stride>=OCVideoWidth*4 && CVPixelBufferGetDataSize(pixel)>=stride*OCVideoHeight;
        if (ok) {
            memset(base,0,stride*OCVideoHeight);
            ok=oc_isp_bilinear_bgra(frame,OCFrontStride,OCFrontWidth,OCFrontHeight,&_isp,
                                    0,0,OCVideoWidth,OCVideoHeight,base,stride);
        }
        if (CVPixelBufferUnlockBaseAddress(pixel,0)!=kCVReturnSuccess) ok=false;
        if (ok) {
            CMSampleTimingInfo timing={kCMTimeInvalid,pts,kCMTimeInvalid};
            if (CMSampleBufferCreateReadyWithImageBuffer(NULL,pixel,_format,&timing,&sample)!=noErr)
                sample=NULL;
        }
    }
    CVPixelBufferRelease(pixel);
    return sample;
}
@end
