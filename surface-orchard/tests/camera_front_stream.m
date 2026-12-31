#import "FrontProvider.h"
#import "FrontPump.h"
#import <CoreMediaIO/CMIOExtensionDevice.h>
#include <assert.h>
#include <time.h>
#include <unistd.h>

// Linked only into the test binary. Nothing here opens hardware or starts a CMIO service.
typedef enum { Good, Short, TestBars, Repeat, Future, Old, WrongStride, IOError, BeforeOpen,
               CrossCamera, WrongPayload, PaddingOnly, WrongHeight, WrongVersion } PacketMode;
@interface SourceFixture : NSObject <OCSceneSource>
@property BOOL present;
@property NSUInteger opens, reads, closes;
@property uint64_t sequence;
@property uint64_t openedAt;
@property PacketMode mode;
@property unsigned videoRate;
@property BOOL broken, busy;
@end
@implementation SourceFixture
- (BOOL)available { return self.present; }
- (IOReturn)open {
    self.opens++; self.openedAt=clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    return self.present ? kIOReturnSuccess : kIOReturnNoDevice;
}
- (IOReturn)finish:(OCFrontHeader *)h length:(size_t *)n {
    self.reads++;
    if (self.busy) return kIOReturnBusy;
    if (self.mode!=Repeat) self.sequence++;
    h->sequence=self.sequence;
    h->hostNS=clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    switch (self.mode) {
    case Short: --*n; break;
    case TestBars: h->scene=0; break;
    case Future: h->hostNS+=1000000000ull; break;
    case Old: h->hostNS-=3000000001ull; break;
    case BeforeOpen: h->hostNS=self.openedAt-1; break;
    case WrongStride: ++h->stride; break;
    case CrossCamera: h->magic=h->magic==OC_FRONT_MAGIC ? OC_REAR_MAGIC : OC_FRONT_MAGIC; break;
    case WrongPayload: --h->payloadBytes; break;
    case WrongHeight: --h->height; break;
    case WrongVersion: ++h->version; break;
    case IOError: return kIOReturnIOError;
    default: break;
    }
    return kIOReturnSuccess;
}
- (void)close { self.closes++; }
@end

@interface Fixture : SourceFixture <OCFrameInput>
@end
@implementation Fixture
- (IOReturn)readPacket:(OCFrontPacket *)p length:(size_t *)n {
    assert(*n==sizeof(*p));
    p->header=(OCFrontHeader){OC_FRONT_MAGIC,OC_FRONT_VERSION,sizeof(p->header),OCFrontWidth,
        OCFrontHeight,OCFrontStride,OCFrontBytes,1,0,0};
    memset(p->raw,0x42,sizeof(p->raw));
    return [self finish:&p->header length:n];
}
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

@interface RearFixture : SourceFixture <OCRearFrameInput>
@end
@implementation RearFixture
- (instancetype)init {
    if ((self=[super init])) self.videoRate=OCRearRate;
    return self;
}
- (IOReturn)readRearPacket:(OCRearPacket *)p length:(size_t *)n {
    assert(*n==sizeof(*p));
    p->header=(OCFrontHeader){OC_REAR_MAGIC,OC_REAR_VERSION,sizeof(p->header),OCRearVideoWidth,
        OCRearVideoHeight,OCRearStride,OCRearBytes,1,0,0};
    // Unrotated BGGR: only the bottom-right quadrant is red.
    static uint8_t pixels[OCRearBytes];
    static dispatch_once_t once;
    dispatch_once(&once,^{
        for (unsigned y=0;y<OCRearVideoHeight;++y) for (unsigned x=0;x<OCRearVideoWidth;++x) {
            unsigned raw=(x>=400 && y>=300 && (x&1) && (y&1)) ? 1023 : 64;
            unsigned bit=x/25*256+x%25*10;
            for (unsigned i=0;i<10;++i)
                if (raw&(1u<<i)) pixels[y*OCRearStride+(bit+i)/8]|=1u<<((bit+i)%8);
        }
    });
    if (self.mode==PaddingOnly) {
        memset(p->raw,0,OCRearBytes);
        for (unsigned i=31;i<OCRearBytes;i+=32) p->raw[i]=0xfc;
    } else memcpy(p->raw,pixels,OCRearBytes);
    return [self finish:&p->header length:n];
}
@end

@interface InfraredFixture : SourceFixture <OCInfraredFrameInput>
@property BOOL armed;
@end
static void infrared(OrchardFrontProvider *p,dispatch_queue_t q,InfraredFixture *ir);
static void switching(OrchardFrontProvider *p,dispatch_queue_t q,Fixture *f,RearFixture *r);
static void publication(void) {
    Fixture *f=[Fixture new];
    RearFixture *r=[RearFixture new];
    InfraredFixture *ir=[InfraredFixture new];
    ir.videoRate=1;
    dispatch_queue_t q=dispatch_queue_create("test.front.provider",DISPATCH_QUEUE_SERIAL);
    OrchardFrontProvider *p=[[OrchardFrontProvider alloc] initWithInput:f rear:r infrared:ir queue:q];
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
    switching(p,q,f,r);
    r.present=YES;
    infrared(p,q,ir);
}

static CMIOExtensionStream *streamNamed(OrchardFrontProvider *p,NSString *name) {
    for (CMIOExtensionDevice *d in p.provider.devices)
        if ([d.localizedName isEqual:name] && d.streams.count==1) return d.streams.firstObject;
    return nil;
}
static NSString *mode(id<CMIOExtensionDeviceSource> d) {
    NSString *key=@"4cc_oisp_glob_0000";
    assert([d.availableProperties containsObject:key]);
    CMIOExtensionDeviceProperties *p=[d devicePropertiesForProperties:[NSSet setWithObject:key] error:NULL];
    assert(p.propertiesDictionary.count==1);
    return p.propertiesDictionary[key].value;
}
static BOOL setMode(id<CMIOExtensionDeviceSource> d,id value) {
    CMIOExtensionDeviceProperties *p=[CMIOExtensionDeviceProperties devicePropertiesWithDictionary:@{
        @"4cc_oisp_glob_0000":[CMIOExtensionPropertyState propertyStateWithValue:value]}];
    return [d setDeviceProperties:p error:NULL];
}
static void switching(OrchardFrontProvider *p,dispatch_queue_t q,Fixture *f,RearFixture *r) {
    assert(![[OrchardFrontProvider alloc] initWithInput:f rear:(id)f queue:q]);
    // Keep timer delivery off this serial queue until every stream is closed.
    dispatch_sync(q,^{
        f.present=YES; f.videoRate=OCFrontLiveRate;
        assert([p connectClient:(id)f error:NULL] && p.provider.devices.count==1 && !f.opens && !r.opens);
        r.present=YES;
        assert([p connectClient:(id)f error:NULL] && p.provider.devices.count==2);
        CMIOExtensionStream *front=streamNamed(p,@"Surface Front Camera");
        CMIOExtensionStream *rear=streamNamed(p,@"Surface Rear Camera");
        assert(front && rear && ![front.streamID isEqual:rear.streamID]);
        id<CMIOExtensionDeviceSource> fd=nil, rd=nil;
        for (CMIOExtensionDevice *device in p.provider.devices) {
            if (device.streams.firstObject==front) fd=device.source;
            if (device.streams.firstObject==rear) rd=device.source;
        }
        assert(fd && rd);
        assert([mode(fd) isEqual:@"enhanced"] && [mode(rd) isEqual:@"enhanced"]);
        assert(!setMode(fd,@"other") && !setMode(fd,@1));
        NSString *mirror=@"4cc_omir_glob_0000";
        assert([fd.availableProperties containsObject:mirror] && [rd.availableProperties containsObject:mirror]);
        NSSet *key=[NSSet setWithObject:mirror];
        assert([[fd devicePropertiesForProperties:key error:NULL].propertiesDictionary[mirror].value
                isEqual:@"normal"]);
        CMIOExtensionDeviceProperties *edit=[rd devicePropertiesForProperties:[NSSet setWithObject:mirror] error:NULL];
        assert([edit.propertiesDictionary[mirror].value isEqual:@"mirrored"]);
        assert([fd setDeviceProperties:edit error:NULL]);
        assert([[fd devicePropertiesForProperties:key error:NULL].propertiesDictionary[mirror].value
                isEqual:@"mirrored"]);
        [edit setPropertyState:[CMIOExtensionPropertyState propertyStateWithValue:@"bad"] forProperty:mirror];
        [edit setPropertyState:[CMIOExtensionPropertyState propertyStateWithValue:@"original"]
                   forProperty:@"4cc_oisp_glob_0000"];
        assert(![rd setDeviceProperties:edit error:NULL] && [mode(rd) isEqual:@"enhanced"]);
        [edit setPropertyState:[CMIOExtensionPropertyState propertyStateWithValue:@"normal"] forProperty:mirror];
        assert([rd setDeviceProperties:edit error:NULL] && [mode(rd) isEqual:@"original"]);
        assert([[fd devicePropertiesForProperties:key error:NULL].propertiesDictionary[mirror].value
                isEqual:@"mirrored"]);
        assert([mode(fd) isEqual:@"enhanced"] && !r.opens && !f.opens);
        id<CMIOExtensionStreamSource> a=front.source, b=rear.source;
        CMIOExtensionStreamFormat *fmt=b.formats.firstObject;
        CMVideoDimensions d=CMVideoFormatDescriptionGetDimensions(fmt.formatDescription);
        assert(d.width==800 && d.height==600 && CMTimeCompare(fmt.minFrameDuration,CMTimeMake(1,24))==0);
        NSError *error=nil;
        assert([a startStreamAndReturnError:NULL] && [a startStreamAndReturnError:NULL]);
        assert(setMode(fd,@"enhanced") && [mode(fd) isEqual:@"enhanced"]);
        assert(setMode(fd,@"original") && [mode(fd) isEqual:@"original"] && !f.closes);
        assert(f.opens==1 && ![b startStreamAndReturnError:&error] && error.code==kIOReturnBusy);
        assert([a stopStreamAndReturnError:NULL] && !f.closes && ![b startStreamAndReturnError:NULL]);
        assert([a stopStreamAndReturnError:NULL] && f.closes==1 && !r.opens);
        assert([b startStreamAndReturnError:NULL] && ![a startStreamAndReturnError:NULL]);
        r.present=NO;
        assert([p connectClient:(id)f error:NULL] && p.provider.devices.count==1 && r.closes==1);
        assert(![b startStreamAndReturnError:&error] && error.code==kIOReturnNoDevice);
        assert([a startStreamAndReturnError:NULL] && f.opens==2);
        r.present=YES;
        assert([p connectClient:(id)f error:NULL] && p.provider.devices.count==2);
        CMIOExtensionStream *again=streamNamed(p,@"Surface Rear Camera");
        assert(again!=rear && [again.streamID isEqual:rear.streamID]);
        for (CMIOExtensionDevice *device in p.provider.devices)
            if (device.streams.firstObject==again) assert([mode(device.source) isEqual:@"enhanced"]);
        assert([b stopStreamAndReturnError:NULL] && ![again.source startStreamAndReturnError:NULL]);
        r.present=NO;
        assert([p connectClient:(id)f error:NULL] && f.closes==1 && r.closes==1);
        assert([a stopStreamAndReturnError:NULL] && f.closes==2);
        assert(!f.reads && !r.reads);
    });
}

@implementation InfraredFixture
- (pid_t)pid { return getpid(); }
- (NSString *)signingID { return @"art.lazying.orchard-camera-viewer"; }
- (IOReturn)readPreview:(OCInfraredPacket *)p length:(size_t *)n {
    assert(self.armed && *n==sizeof(*p));
    self.armed=NO;
    p->header=(OCFrontHeader){OC_IR_MAGIC,OC_IR_VERSION,sizeof(p->header),OCIRWidth,
        OCIRHeight,OCIRStride,OCIRBytes,1,0,0};
    memset(p->raw,0,OCIRBytes);
    if (self.mode==PaddingOnly) p->raw[OCIRStride-1]=1;
    else { p->raw[0]=255; p->raw[1]=3; }
    return [self finish:&p->header length:n];
}
@end

static void infrared(OrchardFrontProvider *provider,dispatch_queue_t q,InfraredFixture *ir) {
    uint8_t marker=1;
    NSData *mark=[NSData dataWithBytes:&marker length:1];
    assert(OCInfraredSourceSupported(@1,mark,@YES));
    assert(!OCInfraredSourceSupported(@YES,mark,@YES) && !OCInfraredSourceSupported(@1.0,mark,@YES));
    assert(!OCInfraredSourceSupported(@1,nil,@YES) && !OCInfraredSourceSupported(@1,mark,@1));
    assert(!OCInfraredViewer(0,@"art.lazying.orchard-camera-viewer") && !OCInfraredViewer(getpid(),@"other"));
    dispatch_sync(q,^{
        ir.present=YES;
        assert([provider connectClient:(id)ir error:NULL] && provider.provider.devices.count==3);
        CMIOExtensionStream *s=streamNamed(provider,@"Surface Infrared Camera");
        assert(s && [s.streamID.UUIDString isEqual:@"CEC609CB-E947-4054-9244-57C70870B34D"]);
        assert(![s.source authorizedToStartStreamForClient:(id)ir] && !ir.opens && !ir.reads);
        ir.armed=YES;
        assert(![s.source authorizedToStartStreamForClient:(id)ir] && !ir.opens && !ir.reads);
        assert(![s.source startStreamAndReturnError:NULL] && !ir.opens);
        ir.armed=NO;
        ir.present=NO;
        assert([provider connectClient:(id)ir error:NULL] && provider.provider.devices.count==2);
        assert(!streamNamed(provider,@"Surface Infrared Camera"));
    });
    ir.present=YES;
    __block unsigned delivered=0;
    OrchardFrontPump *pump=[[OrchardFrontPump alloc] initWithInput:ir sink:^(CMSampleBufferRef sample,
        CMIOExtensionStreamDiscontinuityFlags flags,uint64_t ns) {
        assert(ir.opens==ir.closes && ns && !flags);
        CVPixelBufferRef img=CMSampleBufferGetImageBuffer(sample);
        assert(CVPixelBufferGetWidth(img)==640 && CVPixelBufferGetHeight(img)==480);
        assert(CVPixelBufferLockBaseAddress(img,kCVPixelBufferLock_ReadOnly)==kCVReturnSuccess);
        const uint8_t expected[]={255,255,255,255,0,0,0,255};
        assert(!memcmp(CVPixelBufferGetBaseAddress(img),expected,sizeof(expected)));
        assert(CVPixelBufferUnlockBaseAddress(img,kCVPixelBufferLock_ReadOnly)==kCVReturnSuccess);
        ++delivered;
    }];
    assert(pump && !pump.mirrored && !pump.enhanced && [pump start]==kIOReturnNotReady);
    for (unsigned mode=Good;mode<=WrongVersion;++mode) {
        if (mode==Repeat) continue;
        ir.mode=mode; ir.armed=YES;
        assert(![pump start] && [pump start]==kIOReturnNotReady);
        IOReturn rc=[pump tick];
        assert((rc==kIOReturnSuccess)==(mode==Good));
        assert([pump tick]==kIOReturnNotOpen && delivered==1 && !ir.armed);
        [pump stop];
    }
    assert(ir.opens==ir.reads && ir.closes==ir.opens);
    puts("Passive IR: isolated discovery, one frame, grayscale, close before delivery and malformed reads passed.");
}

static void checkRearImage(CVPixelBufferRef img, BOOL mirrored) {
    assert(CVPixelBufferGetWidth(img)==800 && CVPixelBufferGetHeight(img)==600);
    assert(CVPixelBufferGetPixelFormatType(img)==kCVPixelFormatType_32BGRA);
    assert(CVPixelBufferLockBaseAddress(img,kCVPixelBufferLock_ReadOnly)==kCVReturnSuccess);
    const uint8_t black[]={0,0,0,255}, red[]={0,0,255,255};
    const uint8_t *row=CVPixelBufferGetBaseAddress(img);
    assert(!memcmp(row,mirrored ? black : red,4) && !memcmp(row+799*4,mirrored ? red : black,4));
    row+=599*CVPixelBufferGetBytesPerRow(img);
    assert(!memcmp(row,black,4) && !memcmp(row+799*4,black,4));
    assert(CVPixelBufferUnlockBaseAddress(img,kCVPixelBufferLock_ReadOnly)==kCVReturnSuccess);
}
static void delivery(SourceFixture<OCSceneSource> *f) {
    BOOL rear=[f conformsToProtocol:@protocol(OCRearFrameInput)];
    __block BOOL mirrored=rear;
    f.present=YES;
    NSMutableArray *held=[NSMutableArray new];
    __block unsigned delivered=0;
    __block CMIOExtensionStreamDiscontinuityFlags last;
    OrchardFrontPump *pump=[[OrchardFrontPump alloc] initWithInput:f sink:^(CMSampleBufferRef sample,
        CMIOExtensionStreamDiscontinuityFlags flags,uint64_t ns) {
        assert(CMSampleBufferDataIsReady(sample));
        assert(CMTimeCompare(CMSampleBufferGetPresentationTimeStamp(sample),CMTimeMake(ns,1000000000))==0);
        assert(CVPixelBufferGetIOSurface(CMSampleBufferGetImageBuffer(sample)));
        if (rear) checkRearImage(CMSampleBufferGetImageBuffer(sample),mirrored);
        [held addObject:(__bridge id)sample]; last=flags; ++delivered;
    }];
    assert(pump && pump.mirrored==rear && pump.enhanced);
    pump.mirrored=YES;
    assert(pump.mirrored);
    pump.mirrored=rear;
    pump.enhanced=NO;
    assert([pump tick]==kIOReturnNotOpen && ![pump start] && ![pump start]);
    assert(f.opens==1 && f.reads==0);
    assert(OCColorSurfaceLimit==6);
    for (int i=0;i<OCColorSurfaceLimit;i++) assert(![pump tick]);
    assert(delivered==OCColorSurfaceLimit && last==CMIOExtensionStreamDiscontinuityFlagNone);
    for (int i=0;i<25;i++) assert(![pump tick] && delivered==OCColorSurfaceLimit);
    [held removeAllObjects];
    assert(!pump.enhanced);
    pump.enhanced=YES;
    mirrored=NO;
    pump.mirrored=mirrored;
    assert(![pump tick] && delivered==OCColorSurfaceLimit+1 && last==CMIOExtensionStreamDiscontinuityFlagSampleDropped);
    f.sequence++;
    assert(![pump tick] && delivered==OCColorSurfaceLimit+2 && last==CMIOExtensionStreamDiscontinuityFlagSampleDropped);
    pump.enhanced=NO;
    assert(![pump tick] && delivered==OCColorSurfaceLimit+3 && last==CMIOExtensionStreamDiscontinuityFlagNone);
    [pump stop]; assert(!f.closes);
    [pump stop]; [pump stop]; assert(f.closes==1 && [pump tick]==kIOReturnNotOpen);
    [held removeAllObjects];
    for (PacketMode mode=Short; mode<=WrongVersion; mode++) {
        if (!rear && mode==PaddingOnly) continue;
        NSUInteger closes=f.closes;
        f.mode=Good; assert(![pump start] && ![pump tick]);
        [held removeAllObjects]; unsigned before=delivered;
        f.mode=mode; assert([pump tick]!=kIOReturnSuccess && before==delivered && f.closes==closes+1);
        NSUInteger reads=f.reads;
        assert([pump tick]==kIOReturnNotOpen && reads==f.reads && [pump start]==kIOReturnNotReady);
        [pump stop]; assert(f.closes==closes+1);
    }
    f.mode=Good;
    assert(![pump start]);
    for (unsigned i=0;i<24;++i) {
        unsigned before=delivered;
        assert(![pump tick] && delivered==before+1 && !last);
        [held removeAllObjects];
    }
    [pump invalidate]; assert(f.opens==f.closes);
    if (rear) {
        f.videoRate=1;
        assert([pump start]==kIOReturnNotReady);
        assert(![[OrchardFrontPump alloc] initWithInput:f sink:^(CMSampleBufferRef image,
            CMIOExtensionStreamDiscontinuityFlags flags,uint64_t timestamp) {
            (void)image; (void)flags; (void)timestamp; assert(0);
        }]);
    }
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
static void lockContention(SourceFixture *f) {
    f.present=YES;
    f.videoRate=[f conformsToProtocol:@protocol(OCRearFrameInput)] ? (unsigned)OCRearRate : (unsigned)OCFrontLiveRate;
    __block unsigned count=0;
    __block uint64_t last=0;
    __block CMIOExtensionStreamDiscontinuityFlags flags=0;
    OrchardFrontPump *p=[[OrchardFrontPump alloc] initWithInput:f sink:^(CMSampleBufferRef image,
        CMIOExtensionStreamDiscontinuityFlags discontinuity,uint64_t timestamp) {
        assert(timestamp>last && CMSampleBufferDataIsReady(image));
        ++count; last=timestamp; flags=discontinuity;
    }];
    p.enhanced=NO;
    assert(![p start] && ![p tick] && count==1 && !flags);
    f.busy=YES;
    assert(![p tick] && ![p tick] && count==1 && f.reads==3);
    f.busy=NO;
    assert(![p tick] && count==2 && flags==CMIOExtensionStreamDiscontinuityFlagSampleDropped);
    assert(![p tick] && count==3 && !flags && f.opens==1 && !f.closes);
    f.busy=YES;
    assert(![p tick] && ![p tick] && [p tick]==kIOReturnBusy && count==3 && f.closes==1);
    assert([p tick]==kIOReturnNotOpen && f.opens==1);
    [p stop];
    f.busy=NO;
    assert(![p start] && ![p tick] && count==4 && !flags);
    f.busy=YES;
    usleep(155000);
    assert([p tick]==kIOReturnBusy && f.closes==2 && count==4);
    [p stop];
}
static void delayedDelivery(SourceFixture *f) {
    f.present=YES;
    f.videoRate=[f conformsToProtocol:@protocol(OCRearFrameInput)] ? (unsigned)OCRearRate : (unsigned)OCFrontLiveRate;
    __block unsigned count=0;
    __block CMIOExtensionStreamDiscontinuityFlags flags=0;
    OrchardFrontPump *p=[[OrchardFrontPump alloc] initWithInput:f sink:^(CMSampleBufferRef image,
        CMIOExtensionStreamDiscontinuityFlags discontinuity,uint64_t timestamp) {
        assert(timestamp && CMSampleBufferDataIsReady(image));
        ++count; flags=discontinuity;
    }];
    p.enhanced=NO;
    assert(![p start]);
    assert(![p tickForExpirations:0] && !count && !f.reads);
    assert(![p tickForExpirations:2] && count==1 && !flags && f.reads==1);
    assert(![p tickForExpirations:3] && count==2 && f.reads==2);
    assert(flags==CMIOExtensionStreamDiscontinuityFlagSampleDropped);
    assert(![p tick] && count==3 && !flags);
    assert(![p tickForExpirations:ULONG_MAX] && count==4 && f.reads==4);
    assert(flags==CMIOExtensionStreamDiscontinuityFlagSampleDropped);
    [p stop];
    assert([p tickForExpirations:2]==kIOReturnNotOpen && f.closes==1 && f.reads==4);
    assert(![p start] && ![p tick] && count==5 && !flags && f.opens==2);
    [p stop];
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
    @autoreleasepool {
        assert(OCRearSourceSupported(@1,@24,@YES,nil));
        assert(!OCRearSourceSupported(@1,@24,@YES,@"OV8865 bars verified"));
        assert(!OCRearSourceSupported(nil,nil,@YES,@"idle"));
        assert(!OCRearSourceSupported(@1,@24,@1,nil));
        assert(!OCRearSourceSupported(@YES,@24,@YES,nil));
        assert(!OCRearSourceSupported(@1,@24.0,@YES,nil));
        assert(!OCRearSourceSupported(@1,@30,@YES,nil));
        assert(!OCRearSourceSupported(@"1",@24,@YES,nil));
        OrchardRearInput *rear=[OrchardRearInput new];
        assert(![rear conformsToProtocol:@protocol(OCFrameInput)]);
        assert([rear readRearPacket:NULL length:NULL]==kIOReturnNotOpen);
        publication(); delivery([Fixture new]); delivery([RearFixture new]);
        bursts(); continuous(); lockContention([Fixture new]); lockContention([RearFixture new]);
        delayedDelivery([Fixture new]); delayedDelivery([RearFixture new]);
    }
    puts("Front and rear CMIO publication, switching, packet validation and streaming passed (fixtures only).");
    return 0;
}
