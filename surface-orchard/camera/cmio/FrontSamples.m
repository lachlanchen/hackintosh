#import "FrontSamples.h"
#import "oc_isp.h"
#import <CoreVideo/CoreVideo.h>
#include <string.h>

@implementation OrchardFrontSamples {
    CVPixelBufferPoolRef _pool;
    CMVideoFormatDescriptionRef _format;
    NSDictionary *_limits;
    oc_isp_params _isp;
    oc_isp_balance _balance;
    unsigned _width, _height, _rawStride;
    BOOL _rear, _infrared;
}
- (instancetype)init {
    return [self initForRear:NO];
}
- (instancetype)initForRear:(BOOL)rear {
    return [self initForRear:rear infrared:NO];
}
- (instancetype)initForInfrared {
    return [self initForRear:NO infrared:YES];
}
- (instancetype)initForRear:(BOOL)rear infrared:(BOOL)infrared {
    if (!(self=[super init])) return nil;
    _rear=rear;
    _infrared=infrared;
    _enhanced=!infrared;
    _mirrored=rear;
    _width=rear ? OCRearVideoWidth : OCVideoWidth;
    _height=rear ? OCRearVideoHeight : OCVideoHeight;
    _rawStride=rear ? OCRearStride : OCFrontStride;
    if (infrared) { _width=OCIRWidth; _height=OCIRHeight; _rawStride=OCIRStride; }
    oc_isp_defaults(&_isp);
    NSDictionary *attrs=@{(id)kCVPixelBufferWidthKey:@(_width),
                          (id)kCVPixelBufferHeightKey:@(_height),
                          (id)kCVPixelBufferPixelFormatTypeKey:@(kCVPixelFormatType_32BGRA),
                          (id)kCVPixelBufferIOSurfacePropertiesKey:@{}};
    _limits=@{(id)kCVPixelBufferPoolAllocationThresholdKey:@(infrared ? 3 : OCColorSurfaceLimit)};
    if (CVPixelBufferPoolCreate(NULL,NULL,(__bridge CFDictionaryRef)attrs,&_pool)!=kCVReturnSuccess)
        return nil;
    if (CMVideoFormatDescriptionCreate(NULL,kCVPixelFormatType_32BGRA,_width,_height,
                                       NULL,&_format)!=noErr) return nil;
    return self;
}
- (CMVideoFormatDescriptionRef)format { return _format; }
- (void)resetBalance { _balance=(oc_isp_balance){0}; }
- (void)setEnhanced:(BOOL)value {
    if (_enhanced!=value) [self resetBalance];
    _enhanced=value;
}
- (void)dealloc { if (_format) CFRelease(_format); if (_pool) CVPixelBufferPoolRelease(_pool); }
- (CMSampleBufferRef)copySample:(const void *)frame length:(size_t)length atTime:(CMTime)pts {
    if (!frame || length!=_rawStride*_height || !CMTIME_IS_NUMERIC(pts) || pts.value<0) return NULL;
    CVPixelBufferRef pixel=NULL;
    if (CVPixelBufferPoolCreatePixelBufferWithAuxAttributes(NULL,_pool,(__bridge CFDictionaryRef)_limits,
                                                           &pixel)!=kCVReturnSuccess) return NULL;
    CMSampleBufferRef sample=NULL;
    if (CVPixelBufferLockBaseAddress(pixel,0)==kCVReturnSuccess) {
        size_t stride=CVPixelBufferGetBytesPerRow(pixel);
        void *base=CVPixelBufferGetBaseAddress(pixel);
        bool ok=base && stride>=_width*4 && CVPixelBufferGetDataSize(pixel)/stride>=_height &&
                (!(_rear || _mirrored) || (!((uintptr_t)base%_Alignof(uint32_t)) && !(stride%sizeof(uint32_t))));
        if (ok) {
            memset(base,0,stride*_height);
            if (_infrared)
                ok=oc_isp_ov7251_bgra(frame,length,base,CVPixelBufferGetDataSize(pixel),stride);
            else if (_rear && _enhanced)
                ok=oc_isp_rear_enhanced_bgra(frame,length,_rawStride,_width,_height,_isp.order,
                                             &_balance,base,CVPixelBufferGetDataSize(pixel),stride);
            else if (_enhanced)
                ok=oc_isp_enhanced_bgra(frame,length,_rawStride,_width,_height,_isp.order,
                                        &_balance,base,CVPixelBufferGetDataSize(pixel),stride);
            else
                ok=oc_isp_bilinear_bgra(frame,_rawStride,_width,_height,&_isp,
                                        0,0,_width,_height,base,stride);
            if (ok && !_rear && _mirrored) for (unsigned y=0;y<_height;++y) {
                uint32_t *row=(uint32_t *)((uint8_t *)base+y*stride);
                for (unsigned x=0;x<_width/2;++x) {
                    uint32_t swap=row[x];
                    row[x]=row[_width-1-x];
                    row[_width-1-x]=swap;
                }
            }
            // CAMR is mounted at 180 degrees. A horizontal mirror after that
            // rotation is just a row reversal. Keep both operations after ISP.
            if (ok && _rear) for (unsigned y=0;y<_height/2;++y) {
                uint32_t *top=(uint32_t *)((uint8_t *)base+y*stride);
                uint32_t *bottom=(uint32_t *)((uint8_t *)base+(_height-y-1)*stride);
                for (unsigned x=0;x<_width;++x) {
                    uint32_t swap=top[x];
                    unsigned src=_mirrored ? x : _width-1-x;
                    top[x]=bottom[src];
                    bottom[src]=swap;
                }
            }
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
