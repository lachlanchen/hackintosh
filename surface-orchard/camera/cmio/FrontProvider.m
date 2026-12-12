#import "FrontProvider.h"
#import "FrontPump.h"
#import <CoreMediaIO/CMIOExtensionDevice.h>
#import <IOKit/audio/IOAudioTypes.h>

static BOOL result(IOReturn status,NSError **error) {
    if (status && error) *error=[NSError errorWithDomain:NSMachErrorDomain code:status userInfo:nil];
    return status==kIOReturnSuccess;
}

@interface OCFrontStream : NSObject <CMIOExtensionStreamSource>
- (instancetype)initWithInput:(id<OCFrameInput>)input queue:(dispatch_queue_t)queue;
- (void)invalidate;
@property(nonatomic,readonly) CMIOExtensionStream *stream;
@end

@implementation OCFrontStream {
    id<OCFrameInput> _input;
    dispatch_queue_t _queue;
    dispatch_source_t _timer;
    OrchardFrontPump *_pump;
    CMIOExtensionStreamFormat *_format;
    CMTime _duration;
    NSUInteger _starts;
    BOOL _retired;
}
- (instancetype)initWithInput:(id<OCFrameInput>)input queue:(dispatch_queue_t)queue {
    if (!(self=[super init])) return nil;
    _input=input; _queue=queue;
    __weak OCFrontStream *weakSelf=self;
    _pump=[[OrchardFrontPump alloc] initWithInput:input sink:^(CMSampleBufferRef sample,
             CMIOExtensionStreamDiscontinuityFlags flags,uint64_t hostNS) {
        [weakSelf.stream sendSampleBuffer:sample discontinuity:flags hostTimeInNanoseconds:hostNS];
    }];
    if (!_pump) return nil;
    _duration=_pump.videoRate ? CMTimeMake(1,_pump.videoRate) : CMTimeMake(2,1);
    _format=[[CMIOExtensionStreamFormat alloc] initWithFormatDescription:_pump.format
       maxFrameDuration:_duration minFrameDuration:_duration validFrameDurations:nil];
    _stream=[[CMIOExtensionStream alloc] initWithLocalizedName:@"Surface Front Video"
        streamID:[[NSUUID alloc] initWithUUIDString:@"9B1068D5-E030-4175-A22C-6B9F54F38D87"]
        direction:CMIOExtensionStreamDirectionSource clockType:CMIOExtensionStreamClockTypeHostTime source:self];
    return _stream && _format ? self : nil;
}
- (NSArray *)formats { return @[_format]; }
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
    if (_retired) return result(kIOReturnNoDevice,error);
    if (!result([_pump start],error)) return NO;
    if (_starts++) return YES;
    _timer=dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER,0,0,_queue);
    if (!_timer) { --_starts; [_pump stop]; return result(kIOReturnNoResources,error); }
    __weak OCFrontStream *weakSelf=self;
    dispatch_source_set_event_handler(_timer,^{
        OCFrontStream *s=weakSelf;
        if (s && [s->_pump tick]!=kIOReturnSuccess) [s cancelTimer];
    });
    uint64_t period=CMTimeConvertScale(_duration,NSEC_PER_SEC,kCMTimeRoundingMethod_Default).value;
    dispatch_source_set_timer(_timer,DISPATCH_TIME_NOW,period,3*NSEC_PER_MSEC);
    dispatch_activate(_timer);
    return YES;
}
- (BOOL)stopStreamAndReturnError:(NSError **)error {
    if (_starts) { if (!--_starts) [self cancelTimer]; [_pump stop]; }
    return YES;
}
- (void)invalidate { _retired=YES; _starts=0; [self cancelTimer]; [_pump invalidate]; }
- (void)dealloc { [self invalidate]; }
@end

@interface OCFrontDevice : NSObject <CMIOExtensionDeviceSource>
- (instancetype)initWithInput:(id<OCFrameInput>)input queue:(dispatch_queue_t)queue;
@property(nonatomic,readonly) CMIOExtensionDevice *device;
@property(nonatomic,readonly) OCFrontStream *video;
@end
@implementation OCFrontDevice
- (instancetype)initWithInput:(id<OCFrameInput>)input queue:(dispatch_queue_t)queue {
    if (!(self=[super init])) return nil;
    _device=[[CMIOExtensionDevice alloc] initWithLocalizedName:@"Surface Front Camera"
        deviceID:[[NSUUID alloc] initWithUUIDString:@"0A359D7E-F6BF-4793-922C-4EC2A896FBE0"]
        legacyDeviceID:nil source:self];
    _video=[[OCFrontStream alloc] initWithInput:input queue:queue];
    return _video && [_device addStream:_video.stream error:NULL] ? self : nil;
}
- (NSSet *)availableProperties {
    return [NSSet setWithObjects:CMIOExtensionPropertyDeviceTransportType,CMIOExtensionPropertyDeviceModel,nil];
}
- (CMIOExtensionDeviceProperties *)devicePropertiesForProperties:(NSSet *)keys error:(NSError **)error {
    CMIOExtensionDeviceProperties *p=[CMIOExtensionDeviceProperties devicePropertiesWithDictionary:@{}];
    if ([keys containsObject:CMIOExtensionPropertyDeviceTransportType]) p.transportType=@(kIOAudioDeviceTransportTypeBuiltIn);
    if ([keys containsObject:CMIOExtensionPropertyDeviceModel]) p.model=@"Surface Book 2 OV5693";
    return p;
}
- (BOOL)setDeviceProperties:(CMIOExtensionDeviceProperties *)p error:(NSError **)error {
    return result(p.propertiesDictionary.count ? kIOReturnUnsupported : kIOReturnSuccess,error);
}
@end

@implementation OrchardFrontProvider {
    id<OCFrameInput> _input;
    OCFrontDevice *_front;
}
- (instancetype)initWithInput:(id<OCFrameInput>)input queue:(dispatch_queue_t)queue {
    if (!(self=[super init]) || !input || !queue) return nil;
    _input=input;
    _provider=[[CMIOExtensionProvider alloc] initWithSource:self clientQueue:queue];
    if (!_provider || ![self refresh:NULL]) return nil;
    return self;
}
- (BOOL)refresh:(NSError **)error {
    if (![_input available]) {
        if (_front) {
            [_front.video invalidate];
            if (![_provider removeDevice:_front.device error:error]) return NO;
            _front=nil;
        }
    } else if (!_front) {
        OCFrontDevice *front=[[OCFrontDevice alloc] initWithInput:_input queue:_provider.clientQueue];
        if (!front) return result(kIOReturnNoResources,error);
        if (![_provider addDevice:front.device error:error]) return NO;
        _front=front;
    }
    return YES;
}
- (void)hardwareChanged {
    dispatch_async(_provider.clientQueue, ^{
        NSError *error=nil;
        if (![self refresh:&error]) NSLog(@"Front camera discovery failed: %ld",(long)error.code);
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
