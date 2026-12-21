#import "FrontSamples.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>

// Pack a black field with a red right half, including CIO2's inter-block padding.
static void make_fixture(uint8_t *frame) {
    for (unsigned y=0; y<OCFrontHeight; ++y) {
        for (unsigned x=0; x<OCFrontWidth; ++x) {
            unsigned raw=(x>=OCFrontWidth/2 && (x&1) && (y&1)) ? 1023 : 64;
            unsigned bit=(x/25)*256+(x%25)*10;
            for (unsigned i=0; i<10; ++i)
                if (raw&(1u<<i)) frame[y*OCFrontStride+(bit+i)/8]|=1u<<((bit+i)%8);
        }
    }
}

static void checkMirror(OrchardFrontSamples *source,const uint8_t *raw,CMTime pts,BOOL enhanced) {
    source.enhanced=enhanced;
    source.mirrored=NO;
    CMSampleBufferRef normal=[source copySample:raw length:OCFrontBytes atTime:pts];
    source.mirrored=YES;
    CMSampleBufferRef mirror=[source copySample:raw length:OCFrontBytes atTime:pts];
    assert(normal && mirror);
    CVPixelBufferRef a=CMSampleBufferGetImageBuffer(normal), b=CMSampleBufferGetImageBuffer(mirror);
    assert(CVPixelBufferLockBaseAddress(a,kCVPixelBufferLock_ReadOnly)==kCVReturnSuccess);
    assert(CVPixelBufferLockBaseAddress(b,kCVPixelBufferLock_ReadOnly)==kCVReturnSuccess);
    for (unsigned y=0; y<OCVideoHeight; ++y) {
        const uint8_t *left=(uint8_t *)CVPixelBufferGetBaseAddress(a)+y*CVPixelBufferGetBytesPerRow(a);
        const uint8_t *right=(uint8_t *)CVPixelBufferGetBaseAddress(b)+y*CVPixelBufferGetBytesPerRow(b);
        for (unsigned x=0; x<OCVideoWidth; ++x)
            assert(!memcmp(left+4*x,right+4*(OCVideoWidth-1-x),4));
    }
    assert(CVPixelBufferUnlockBaseAddress(a,kCVPixelBufferLock_ReadOnly)==kCVReturnSuccess);
    assert(CVPixelBufferUnlockBaseAddress(b,kCVPixelBufferLock_ReadOnly)==kCVReturnSuccess);
    CFRelease(mirror);
    CFRelease(normal);
}

int main(void) {
    @autoreleasepool {
        OrchardFrontSamples *source=[OrchardFrontSamples new];
        assert(source.enhanced && !source.mirrored);
        source.enhanced=NO;
        uint8_t *raw=calloc(1, OCFrontBytes);
        CMTime pts=CMTimeMake(98765, 1000);
        assert(source && raw);
        make_fixture(raw);
        assert(![source copySample:NULL length:OCFrontBytes atTime:pts]);
        for (NSNumber *count in @[@144, @(OCFrontBytes-1), @(OCFrontBytes+1)])
            assert(![source copySample:raw length:count.unsignedLongValue atTime:pts]);
        assert(![source copySample:raw length:OCFrontBytes atTime:kCMTimeInvalid]);
        assert(![source copySample:raw length:OCFrontBytes atTime:CMTimeMake(-1,1)]);
        CMSampleBufferRef samples[OCColorSurfaceLimit];
        for (unsigned i=0; i<OCColorSurfaceLimit; ++i) {
            samples[i]=[source copySample:raw length:OCFrontBytes atTime:pts];
            assert(samples[i] && CMSampleBufferDataIsReady(samples[i]));
        }
        assert(![source copySample:raw length:OCFrontBytes atTime:pts]);
        CFRelease(samples[2]);
        samples[2]=[source copySample:raw length:OCFrontBytes atTime:pts];
        assert(samples[2]);
        assert(CMTimeCompare(CMSampleBufferGetPresentationTimeStamp(samples[0]),pts)==0);
        CVPixelBufferRef img=CMSampleBufferGetImageBuffer(samples[0]);
        assert(img && CVPixelBufferGetIOSurface(img));
        assert(CMVideoFormatDescriptionMatchesImageBuffer(source.format,img));
        assert(CVPixelBufferGetWidth(img)==640 && CVPixelBufferGetHeight(img)==480);
        assert(CVPixelBufferGetPixelFormatType(img)==kCVPixelFormatType_32BGRA);
        assert(CVPixelBufferLockBaseAddress(img,kCVPixelBufferLock_ReadOnly)==kCVReturnSuccess);
        const uint8_t black[]={0,0,0,255}, red[]={0,0,255,255};
        for (unsigned y=0; y<OCVideoHeight; ++y) {
            const uint8_t *row=(uint8_t *)CVPixelBufferGetBaseAddress(img)+y*CVPixelBufferGetBytesPerRow(img);
            for (unsigned x=0; x<OCVideoWidth; ++x) {
                if (x==OCVideoWidth/2) { // First interpolated red column.
                    assert(row[4*x+2]>0 && row[4*x+3]==255);
                } else assert(memcmp(row+4*x, x<OCVideoWidth/2 ? black : red, 4)==0);
            }
        }
        assert(CVPixelBufferUnlockBaseAddress(img,kCVPixelBufferLock_ReadOnly)==kCVReturnSuccess);
        for (unsigned i=0; i<OCColorSurfaceLimit; ++i) CFRelease(samples[i]);
        // Vary rows so that an unintended vertical flip cannot pass.
        memset(raw,0x65,OCFrontStride*36);
        checkMirror(source,raw,pts,NO);
        checkMirror(source,raw,pts,YES);
        free(raw);
    }
    return 0;
}
