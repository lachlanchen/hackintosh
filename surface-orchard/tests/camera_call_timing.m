// Host-only color conversion and IOSurface timing. No camera, extension or call client.
#import "FrontSamples.h"
#include "../camera/include/FrontContinuous.h"
#include <assert.h>
#include <stdlib.h>
#include <time.h>

enum { Rate=24, Frames=Rate*5, Held=4 };
_Static_assert(Held<OCColorSurfaceLimit && Rate==OCRearRate && Rate==OCFrontLiveRate, "check the live frame budget");

static uint64_t now(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }
static int compare(const void *a,const void *b) {
    uint64_t x=*(const uint64_t *)a,y=*(const uint64_t *)b;
    return (x>y)-(x<y);
}

static void measure(BOOL rear) {
    OrchardFrontSamples *samples=[[OrchardFrontSamples alloc] initForRear:rear];
    assert(samples.enhanced && samples.mirrored==rear);
    const unsigned bytes=rear ? OCRearBytes : OCFrontBytes;
    // Four textured RAW10 fields. Leave the six reserved bits of every block clear.
    uint8_t *raw=malloc(4*bytes);
    assert(raw);
    uint32_t seed=35;
    for (unsigned i=0;i<4*bytes;++i) {
        seed=seed*1664525U+1013904223U;
        raw[i]=(seed>>24)&(i%32==31 ? 3 : 255);
    }
    CMSampleBufferRef held[Held]={0};
    uint64_t elapsed[Frames],worst=0;
    const uint64_t begin=now();
    unsigned count=0,late=0;
    for (unsigned i=0;i<Frames;++i) @autoreleasepool {
        const uint64_t due=begin+i*1000000000ULL/Rate;
        const uint64_t deadline=begin+(i+1)*1000000000ULL/Rate;
        uint64_t start;
        while ((start=now())<due) {
            struct timespec remaining={0,(long)(due-start)};
            nanosleep(&remaining,NULL);
        }
        if (start>=deadline) continue; // no burst catch-up after a scheduler pause
        CMTime pts=CMTimeMake((int64_t)start,NSEC_PER_SEC);
        CMSampleBufferRef frame=[samples copySample:raw+(i%4)*bytes length:bytes atTime:pts];
        uint64_t end=now();
        assert(frame && CMSampleBufferDataIsReady(frame));
        assert(CMTimeCompare(CMSampleBufferGetPresentationTimeStamp(frame),pts)==0);
        CVPixelBufferRef image=CMSampleBufferGetImageBuffer(frame);
        assert(image && CVPixelBufferGetIOSurface(image));
        assert(CMVideoFormatDescriptionMatchesImageBuffer(samples.format,image));
        for (unsigned j=0;j<Held;++j) if (held[j])
            assert(CVPixelBufferGetIOSurface(CMSampleBufferGetImageBuffer(held[j]))!=CVPixelBufferGetIOSurface(image));
        if (held[count%Held]) CFRelease(held[count%Held]);
        held[count%Held]=frame;
        elapsed[count++]=end-start;
        if (end>deadline) ++late;
        if (end-due>worst) worst=end-due;
    }
    for (unsigned i=0;i<Held;++i) if (held[i]) CFRelease(held[i]);
    free(raw);
    assert(count);
    qsort(elapsed,count,sizeof(*elapsed),compare);
    printf("%s Enhanced: %u/%u generated, %u late, %u skipped; conversion ms p50 %.2f p95 %.2f max %.2f; "
           "worst scheduled-to-ready %.2f ms.\n",rear ? "Rear":"Front",count,Frames,late,Frames-count,
           elapsed[(count-1)/2]/1e6,elapsed[(count*95+99)/100-1]/1e6,elapsed[count-1]/1e6,worst/1e6);
}

int main(void) {
    @autoreleasepool {
        measure(NO);
        measure(YES);
        puts("Synthetic RAW10 at 24 Hz. No sensor, video encoder, display, network or app tested.");
    }
}
