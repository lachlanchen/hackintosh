#import "FrontProvider.h"
#import "FrontPump.h"
#import <CoreMediaIO/CMIOExtensionDevice.h>
#include <assert.h>
#include <time.h>
#include <unistd.h>

// Linked only into the test binary. Nothing here opens hardware or starts a CMIO service.
typedef enum { Good, Short, TestBars, Repeat, Future, Old, WrongStride, IOError, BeforeOpen } PacketMode;
@interface Fixture : NSObject <OCFrameInput>
@property BOOL present;
@property NSUInteger opens, reads, closes;
@property uint64_t sequence;
@property uint64_t openedAt;
@property PacketMode mode;
@property unsigned videoRate;
@property BOOL broken;
@end
@implementation Fixture
- (BOOL)available { return self.present; }
- (IOReturn)open {
    self.opens++; self.openedAt=clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    return self.present ? kIOReturnSuccess : kIOReturnNoDevice;
}
- (IOReturn)readPacket:(OCFrontPacket *)p length:(size_t *)n {
    self.reads++;
    assert(*n==sizeof(*p));
    uint64_t now=clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    if (self.mode!=Repeat) self.sequence++;
    p->header=(OCFrontHeader){OC_FRONT_MAGIC,OC_FRONT_VERSION,sizeof(p->header),OCFrontWidth,
        OCFrontHeight,OCFrontStride,OCFrontBytes,1,self.sequence,now};
    memset(p->raw,0x42,sizeof(p->raw));
    switch (self.mode) {
    case Short: --*n; break;
    case TestBars: p->header.scene=0; break;
    case Future: p->header.hostNS=now+1000000000ull; break;
    case Old: p->header.hostNS=now-3000000001ull; break;
    case BeforeOpen: p->header.hostNS=self.openedAt-1; break;
    case WrongStride: ++p->header.stride; break;
    case IOError: return kIOReturnIOError;
    default: break;
    }
    return kIOReturnSuccess;
}
- (void)close { self.closes++; }
- (IOReturn)readBurst:(OCFrontBurst *)burst length:(size_t *)n {
    assert(*n==sizeof(*burst));
    for (unsigned i=0;i<OCFrontCount;++i) {
        size_t bytes=sizeof(OCFrontPacket);
        IOReturn rc=[self readPacket:&burst->frames[i] length:&bytes];
        if (rc) return rc;
    }
    if (self.broken) burst->frames[2].header.sequence--;
    return kIOReturnSuccess;
}
@end

static void publication(void) {
    Fixture *f=[Fixture new];
    dispatch_queue_t q=dispatch_queue_create("test.front.provider",DISPATCH_QUEUE_SERIAL);
    OrchardFrontProvider *p=[[OrchardFrontProvider alloc] initWithInput:f queue:q];
    assert(p && !p.provider.devices.count && !f.opens && !f.reads);
    dispatch_sync(q,^{ assert([p connectClient:(id)f error:NULL]); });
    f.present=YES;
    [p hardwareChanged];
    [p hardwareChanged];
    dispatch_sync(q,^{ assert(p.provider.devices.count==1 && !f.opens && !f.reads); });
    f.present=NO;
    [p hardwareChanged];
    dispatch_sync(q,^{ assert(!p.provider.devices.count && !f.opens && !f.reads); });
    dispatch_sync(q,^{
        f.present=YES;
        assert([p connectClient:(id)f error:NULL]);
        assert(p.provider.devices.count==1);
        CMIOExtensionDevice *d=p.provider.devices.firstObject;
        assert(d.streams.count==1 && [d.localizedName isEqual:@"Surface Front Camera"]);
        id<CMIOExtensionStreamSource> s=d.streams.firstObject.source;
        assert(s.formats.count==1 && [s authorizedToStartStreamForClient:(id)f]);
        CMIOExtensionStreamProperties *props=[s streamPropertiesForProperties:s.availableProperties error:NULL];
        assert([s setStreamProperties:props error:NULL]);
        props.activeFormatIndex=@1;
        assert(![s setStreamProperties:props error:NULL]);
        props.activeFormatIndex=@0;
        props.frameDuration=CFBridgingRelease(CMTimeCopyAsDictionary(CMTimeMake(1,60),NULL));
        assert(![s setStreamProperties:props error:NULL]);
        assert([p connectClient:(id)f error:NULL] && p.provider.devices.firstObject==d);
        f.present=NO;
        assert([p connectClient:(id)f error:NULL] && !p.provider.devices.count);
        assert(![s authorizedToStartStreamForClient:(id)f] && ![s startStreamAndReturnError:NULL]);
        assert(!f.reads && !f.opens && !f.closes);
    });
}

static void delivery(void) {
    Fixture *f=[Fixture new];
    f.present=YES;
    NSMutableArray *held=[NSMutableArray new];
    __block unsigned delivered=0;
    __block CMIOExtensionStreamDiscontinuityFlags last;
    OrchardFrontPump *pump=[[OrchardFrontPump alloc] initWithInput:f sink:^(CMSampleBufferRef sample,
        CMIOExtensionStreamDiscontinuityFlags flags,uint64_t ns) {
        assert(CMSampleBufferDataIsReady(sample));
        assert(CMTimeCompare(CMSampleBufferGetPresentationTimeStamp(sample),CMTimeMake(ns,1000000000))==0);
        assert(CVPixelBufferGetIOSurface(CMSampleBufferGetImageBuffer(sample)));
        [held addObject:(__bridge id)sample]; last=flags; ++delivered;
    }];
    assert([pump tick]==kIOReturnNotOpen && ![pump start] && ![pump start]);
    assert(f.opens==1 && f.reads==0);
    for (int i=0;i<4;i++) assert(![pump tick]);
    assert(delivered==3 && last==CMIOExtensionStreamDiscontinuityFlagNone);
    [held removeAllObjects];
    assert(![pump tick] && delivered==4 && last==CMIOExtensionStreamDiscontinuityFlagSampleDropped);
    f.sequence++;
    assert(![pump tick] && delivered==5 && last==CMIOExtensionStreamDiscontinuityFlagSampleDropped);
    assert(![pump tick] && delivered==6 && last==CMIOExtensionStreamDiscontinuityFlagNone);
    [pump stop]; assert(!f.closes);
    [pump stop]; [pump stop]; assert(f.closes==1 && [pump tick]==kIOReturnNotOpen);
    [held removeAllObjects];
    for (PacketMode mode=Short; mode<=IOError; mode++) {
        NSUInteger closes=f.closes;
        f.mode=Good; assert(![pump start] && ![pump tick]);
        [held removeAllObjects]; unsigned before=delivered;
        f.mode=mode; assert([pump tick]!=kIOReturnSuccess && before==delivered && f.closes==closes+1);
        NSUInteger reads=f.reads;
        assert([pump tick]==kIOReturnNotOpen && reads==f.reads && [pump start]==kIOReturnNotReady);
        [pump stop]; assert(f.closes==closes+1);
    }
    f.mode=BeforeOpen;
    assert(![pump start] && [pump tick]!=kIOReturnSuccess);
    [pump stop];
    [pump invalidate]; assert(f.opens==f.closes);
}
static void bursts(void) {
    Fixture *f=[Fixture new]; f.present=YES; f.videoRate=OCFrontRate;
    __block unsigned count=0;
    __block uint64_t last=0;
    OrchardFrontPump *p=[[OrchardFrontPump alloc] initWithInput:f sink:^(CMSampleBufferRef image,
        CMIOExtensionStreamDiscontinuityFlags flags,uint64_t timestamp) {
        assert(flags==CMIOExtensionStreamDiscontinuityFlagNone ||
               flags==CMIOExtensionStreamDiscontinuityFlagSampleDropped);
        assert(timestamp>last && CMSampleBufferDataIsReady(image)); last=timestamp; ++count;
    }];
    assert(p.videoRate==8 && ![p start]);
    for (unsigned i=0;i<500 && count<10;++i) { assert(![p tick]); usleep(2000); }
    [p stop];
    assert(count==10 && f.closes==1 && [p tick]==kIOReturnNotOpen);
    f.broken=YES;
    assert(![p start]);
    IOReturn result=0;
    for (unsigned i=0;i<500 && !result;++i) { result=[p tick]; usleep(2000); }
    assert(result==kIOReturnBadMessageID && count==10 && f.closes==2);
    [p stop]; f.broken=NO;
    assert(![p start]); [p stop];
    assert(f.opens==3 && f.closes==3 && count==10);
    f.videoRate=2;
    assert([p start]==kIOReturnNotReady && f.opens==3);
}
static void continuous(void) {
    Fixture *f=[Fixture new]; f.present=YES; f.videoRate=OCFrontLiveRate;
    __block unsigned count=0;
    OrchardFrontPump *p=[[OrchardFrontPump alloc] initWithInput:f sink:^(CMSampleBufferRef image,
        CMIOExtensionStreamDiscontinuityFlags flags,uint64_t timestamp) {
        assert(timestamp && !flags && CMSampleBufferDataIsReady(image)); ++count;
    }];
    assert(p.videoRate==24 && ![p start]);
    for (unsigned i=0;i<48;++i) { @autoreleasepool { assert(![p tick]); } }
    assert(f.opens==1 && f.reads==48 && !f.closes && count==48);
    f.mode=IOError;
    assert([p tick]==kIOReturnIOError && f.closes==1 && [p tick]==kIOReturnNotOpen);
    [p stop]; f.mode=Good;
    assert(![p start] && ![p tick]);
    [p stop];
    assert(count==49 && f.opens==2 && f.closes==2);
}
int main(void) {
    @autoreleasepool { publication(); delivery(); bursts(); continuous(); }
    puts("Front CMIO publication, format negotiation, packet validation and stream lifecycle passed (fixtures only).");
    return 0;
}
