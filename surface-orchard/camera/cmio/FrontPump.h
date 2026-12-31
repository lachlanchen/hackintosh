#pragma once
#import "FrontInput.h"
#import <CoreMediaIO/CMIOExtensionStream.h>

typedef void (^OCFrameSink)(CMSampleBufferRef sample,CMIOExtensionStreamDiscontinuityFlags flags,uint64_t hostNS);
// All methods are confined to the provider's serial client queue.
@interface OrchardFrontPump : NSObject
- (instancetype)initWithInput:(id<OCSceneSource>)input sink:(OCFrameSink)sink;
@property(nonatomic,readonly) CMVideoFormatDescriptionRef format;
@property(nonatomic,readonly) unsigned videoRate;
@property(nonatomic) BOOL enhanced;
@property(nonatomic) BOOL mirrored;
- (IOReturn)start;
- (void)stop;
- (IOReturn)tick;
- (IOReturn)tickForExpirations:(unsigned long)expirations;
- (void)invalidate;
@end
