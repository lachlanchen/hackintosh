#import "FrontProvider.h"
#import "FrontPump.h"
#import <CoreMediaIO/CMIOExtensionDevice.h>
#import <IOKit/audio/IOAudioTypes.h>

// Core Media IO custom device property: 'oisp', global, main element.
static CMIOExtensionProperty const OCQuality = @"4cc_oisp_glob_0000";
static CMIOExtensionProperty const OCMirror = @"4cc_omir_glob_0000";

static BOOL result(IOReturn status,NSError **error) {
    if (status && error) *error=[NSError errorWithDomain:NSMachErrorDomain code:status userInfo:nil];
    return status==kIOReturnSuccess;
}

// Both camera streams use the provider's serial queue and share one CIO2 receiver.
@class OCFrontStream;
@interface OCReceiver : NSObject
@property(nonatomic,weak) OCFrontStream *owner;
@end
@implementation OCReceiver
@end

@interface OCFrontStream : NSObject <CMIOExtensionStreamSource>
- (instancetype)initWithInput:(id<OCSceneSource>)input queue:(dispatch_queue_t)queue receiver:(OCReceiver *)receiver;
- (void)invalidate;
@property(nonatomic,readonly) CMIOExtensionStream *stream;
@property(nonatomic) BOOL enhanced;
@property(nonatomic) BOOL mirrored;
@end

@implementation OCFrontStream {
    id<OCSceneSource> _input;
    OCReceiver *_receiver;
    dispatch_queue_t _queue;
    dispatch_source_t _timer;
    OrchardFrontPump *_pump;
    CMIOExtensionStreamFormat *_format;
    CMTime _duration;
    NSUInteger _starts;
    BOOL _retired;
}
- (instancetype)initWithInput:(id<OCSceneSource>)input queue:(dispatch_queue_t)queue receiver:(OCReceiver *)receiver {
    if (!(self=[super init])) return nil;
    _input=input; _queue=queue; _receiver=receiver;
    __weak OCFrontStream *weakSelf=self;
    _pump=[[OrchardFrontPump alloc] initWithInput:input sink:^(CMSampleBufferRef sample,
             CMIOExtensionStreamDiscontinuityFlags flags,uint64_t hostNS) {
        [weakSelf.stream sendSampleBuffer:sample discontinuity:flags hostTimeInNanoseconds:hostNS];
    }];
    if (!_pump) return nil;
    _duration=_pump.videoRate ? CMTimeMake(1,_pump.videoRate) : CMTimeMake(2,1);
    _format=[[CMIOExtensionStreamFormat alloc] initWithFormatDescription:_pump.format
       maxFrameDuration:_duration minFrameDuration:_duration validFrameDurations:nil];
    BOOL rear=[input conformsToProtocol:@protocol(OCRearFrameInput)];
    _stream=[[CMIOExtensionStream alloc] initWithLocalizedName:(rear ? @"Surface Rear Video" : @"Surface Front Video")
        streamID:[[NSUUID alloc] initWithUUIDString:(rear ? @"07E27DF3-B984-4F14-B8E0-A531F0FB25C1" :
                                                          @"9B1068D5-E030-4175-A22C-6B9F54F38D87")]
        direction:CMIOExtensionStreamDirectionSource clockType:CMIOExtensionStreamClockTypeHostTime source:self];
    return _stream && _format ? self : nil;
}
- (NSArray *)formats { return @[_format]; }
- (BOOL)enhanced { return _pump.enhanced; }
- (void)setEnhanced:(BOOL)value { _pump.enhanced=value; }
- (BOOL)mirrored { return _pump.mirrored; }
- (void)setMirrored:(BOOL)value { _pump.mirrored=value; }
- (NSSet *)availableProperties {
    return [NSSet setWithObjects:CMIOExtensionPropertyStreamActiveFormatIndex,
                                 CMIOExtensionPropertyStreamFrameDuration,nil];
}
- (CMIOExtensionStreamProperties *)streamPropertiesForProperties:(NSSet *)keys error:(NSError **)error {
    CMIOExtensionStreamProperties *p=[CMIOExtensionStreamProperties streamPropertiesWithDictionary:@{}];
    if ([keys containsObject:CMIOExtensionPropertyStreamActiveFormatIndex]) p.activeFormatIndex=@0;
    if ([keys containsObject:CMIOExtensionPropertyStreamFrameDuration])
        p.frameDuration=CFBridgingRelease(CMTimeCopyAsDictionary(_duration,NULL));
    return p;
}
- (BOOL)setStreamProperties:(CMIOExtensionStreamProperties *)p error:(NSError **)error {
    if (![[NSSet setWithArray:p.propertiesDictionary.allKeys] isSubsetOfSet:self.availableProperties] ||
        (p.activeFormatIndex && ![p.activeFormatIndex isEqual:@0])) return result(kIOReturnUnsupportedMode,error);
    if (p.frameDuration) {
        CMTime t=CMTimeMakeFromDictionary((__bridge CFDictionaryRef)p.frameDuration);
        if (!CMTIME_IS_NUMERIC(t) || CMTimeCompare(t,_duration)) return result(kIOReturnUnsupportedMode,error);
    }
    return YES;
}
- (BOOL)authorizedToStartStreamForClient:(CMIOExtensionClient *)client { return !_retired && [_input available]; }
- (void)cancelTimer { if (_timer) { dispatch_source_cancel(_timer); _timer=nil; } }
- (BOOL)startStreamAndReturnError:(NSError **)error {
    if (_retired || ![_input available]) return result(kIOReturnNoDevice,error);
    if (_receiver.owner && _receiver.owner!=self) return result(kIOReturnBusy,error);
    if (!result([_pump start],error)) return NO;
    if (_starts++) return YES;
    _timer=dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER,0,0,_queue);
    if (!_timer) { --_starts; [_pump stop]; return result(kIOReturnNoResources,error); }
    _receiver.owner=self;
    __weak OCFrontStream *weakSelf=self;
    __weak dispatch_source_t thisTimer=_timer;
    dispatch_source_set_event_handler(_timer,^{
        OCFrontStream *s=weakSelf;
        if (s && s->_timer && s->_timer==thisTimer && [s->_pump tick]!=kIOReturnSuccess)
            [s cancelTimer];
    });
    uint64_t period=CMTimeConvertScale(_duration,NSEC_PER_SEC,kCMTimeRoundingMethod_Default).value;
    dispatch_source_set_timer(_timer,DISPATCH_TIME_NOW,period,3*NSEC_PER_MSEC);
    dispatch_activate(_timer);
    return YES;
}
- (BOOL)stopStreamAndReturnError:(NSError **)error {
    if (_starts) { if (!--_starts) [self cancelTimer]; [_pump stop]; }
    if (!_starts && _receiver.owner==self) _receiver.owner=nil;
    return YES;
}
- (void)invalidate {
    _retired=YES; _starts=0; [self cancelTimer]; [_pump invalidate];
    if (_receiver.owner==self) _receiver.owner=nil;
}
- (void)dealloc { [self invalidate]; }
@end

@interface OCFrontDevice : NSObject <CMIOExtensionDeviceSource>
- (instancetype)initWithInput:(id<OCSceneSource>)input queue:(dispatch_queue_t)queue receiver:(OCReceiver *)receiver;
@property(nonatomic,readonly) CMIOExtensionDevice *device;
@property(nonatomic,readonly) OCFrontStream *video;
@end
@implementation OCFrontDevice {
    BOOL _rear;
}
- (instancetype)initWithInput:(id<OCSceneSource>)input queue:(dispatch_queue_t)queue receiver:(OCReceiver *)receiver {
    if (!(self=[super init])) return nil;
    _rear=[input conformsToProtocol:@protocol(OCRearFrameInput)];
    _device=[[CMIOExtensionDevice alloc] initWithLocalizedName:(_rear ? @"Surface Rear Camera" : @"Surface Front Camera")
        deviceID:[[NSUUID alloc] initWithUUIDString:(_rear ? @"2E2DC61F-35A3-42DF-AE78-34A0D06559B7" :
                                                            @"0A359D7E-F6BF-4793-922C-4EC2A896FBE0")]
        legacyDeviceID:nil source:self];
    _video=[[OCFrontStream alloc] initWithInput:input queue:queue receiver:receiver];
    return _video && [_device addStream:_video.stream error:NULL] ? self : nil;
}
- (NSSet *)availableProperties {
    NSSet *base=[NSSet setWithObjects:CMIOExtensionPropertyDeviceTransportType,
                                      CMIOExtensionPropertyDeviceModel,OCQuality,nil];
    return _rear ? [base setByAddingObject:OCMirror] : base;
}
- (CMIOExtensionPropertyState *)qualityState {
    return [CMIOExtensionPropertyState propertyStateWithValue:(_video.enhanced ? @"enhanced" : @"original")];
}
- (CMIOExtensionPropertyState *)mirrorState {
    return [CMIOExtensionPropertyState propertyStateWithValue:(_video.mirrored ? @"mirrored" : @"normal")];
}
- (CMIOExtensionDeviceProperties *)devicePropertiesForProperties:(NSSet *)keys error:(NSError **)error {
    CMIOExtensionDeviceProperties *p=[CMIOExtensionDeviceProperties devicePropertiesWithDictionary:@{}];
    if ([keys containsObject:CMIOExtensionPropertyDeviceTransportType]) p.transportType=@(kIOAudioDeviceTransportTypeBuiltIn);
    if ([keys containsObject:CMIOExtensionPropertyDeviceModel])
        p.model=_rear ? @"Surface Book 2 OV8865" : @"Surface Book 2 OV5693";
    if ([keys containsObject:OCQuality]) [p setPropertyState:self.qualityState forProperty:OCQuality];
    if (_rear && [keys containsObject:OCMirror]) [p setPropertyState:self.mirrorState forProperty:OCMirror];
    return p;
}
- (BOOL)setDeviceProperties:(CMIOExtensionDeviceProperties *)p error:(NSError **)error {
    NSDictionary *changes=p.propertiesDictionary;
    if (!changes.count) return YES;
    CMIOExtensionPropertyState *quality=changes[OCQuality], *mirror=_rear ? changes[OCMirror] : nil;
    if (changes.count!=(NSUInteger)(quality!=nil)+(NSUInteger)(mirror!=nil))
        return result(kIOReturnUnsupported,error);
    if ((quality && (![quality.value isKindOfClass:NSString.class] ||
                     ![@[@"original",@"enhanced"] containsObject:quality.value])) ||
        (mirror && (![mirror.value isKindOfClass:NSString.class] ||
                    ![@[@"normal",@"mirrored"] containsObject:mirror.value])))
        return result(kIOReturnBadArgument,error);
    NSMutableDictionary *updated=[NSMutableDictionary dictionary];
    if (quality && _video.enhanced!=[quality.value isEqual:@"enhanced"]) {
        _video.enhanced=[quality.value isEqual:@"enhanced"];
        updated[OCQuality]=self.qualityState;
    }
    if (mirror && _video.mirrored!=[mirror.value isEqual:@"mirrored"]) {
        _video.mirrored=[mirror.value isEqual:@"mirrored"];
        updated[OCMirror]=self.mirrorState;
    }
    if (updated.count) [_device notifyPropertiesChanged:updated];
    return YES;
}
@end

@implementation OrchardFrontProvider {
    id<OCSceneSource> _inputs[2];
    OCFrontDevice *_devices[2];
    OCReceiver *_receiver;
}
- (instancetype)initWithInput:(id<OCFrameInput>)input queue:(dispatch_queue_t)queue {
    return [self initWithInput:input rear:nil queue:queue];
}
- (instancetype)initWithInput:(id<OCFrameInput>)input rear:(id<OCRearFrameInput>)rear
                         queue:(dispatch_queue_t)queue {
    if (!(self=[super init]) || !input || !queue) return nil;
    if (![input conformsToProtocol:@protocol(OCFrameInput)] ||
        [input conformsToProtocol:@protocol(OCRearFrameInput)] ||
        (rear && (![rear conformsToProtocol:@protocol(OCRearFrameInput)] ||
                  [rear conformsToProtocol:@protocol(OCFrameInput)]))) return nil;
    _inputs[0]=input; _inputs[1]=rear;
    _receiver=[OCReceiver new];
    if (!_receiver) return nil;
    _provider=[[CMIOExtensionProvider alloc] initWithSource:self clientQueue:queue];
    if (!_provider || ![self refresh:NULL]) return nil;
    return self;
}
- (BOOL)refresh:(NSError **)error {
    for (unsigned i=0;i<2;++i) {
        id<OCSceneSource> input=_inputs[i];
        if (![input available]) {
            if (!_devices[i]) continue;
            [_devices[i].video invalidate];
            if (![_provider removeDevice:_devices[i].device error:error]) return NO;
            _devices[i]=nil;
        } else if (!_devices[i]) {
            OCFrontDevice *camera=[[OCFrontDevice alloc] initWithInput:input queue:_provider.clientQueue
                                                             receiver:_receiver];
            if (!camera) return result(kIOReturnNoResources,error);
            if (![_provider addDevice:camera.device error:error]) return NO;
            _devices[i]=camera;
        }
    }
    return YES;
}
- (void)hardwareChanged {
    dispatch_async(_provider.clientQueue, ^{
        NSError *error=nil;
        if (![self refresh:&error]) NSLog(@"Surface camera discovery failed: %ld",(long)error.code);
    });
}
- (BOOL)connectClient:(CMIOExtensionClient *)client error:(NSError **)error { return [self refresh:error]; }
- (void)disconnectClient:(CMIOExtensionClient *)client {}
- (NSSet *)availableProperties { return [NSSet setWithObject:CMIOExtensionPropertyProviderManufacturer]; }
- (CMIOExtensionProviderProperties *)providerPropertiesForProperties:(NSSet *)keys error:(NSError **)error {
    CMIOExtensionProviderProperties *p=[CMIOExtensionProviderProperties providerPropertiesWithDictionary:@{}];
    if ([keys containsObject:CMIOExtensionPropertyProviderManufacturer]) p.manufacturer=@"Surface Orchard";
    return p;
}
- (BOOL)setProviderProperties:(CMIOExtensionProviderProperties *)p error:(NSError **)error {
    return result(p.propertiesDictionary.count ? kIOReturnUnsupported : kIOReturnSuccess,error);
}
@end
