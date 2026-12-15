#pragma once
#import "FrontInput.h"
#import <CoreMediaIO/CMIOExtensionProvider.h>

@interface OrchardFrontProvider : NSObject <CMIOExtensionProviderSource>
- (instancetype)initWithInput:(id<OCFrameInput>)input queue:(dispatch_queue_t)queue;
- (instancetype)initWithInput:(id<OCFrameInput>)input rear:(id<OCRearFrameInput>)rear
                         queue:(dispatch_queue_t)queue;
- (instancetype)initWithInput:(id<OCFrameInput>)input rear:(id<OCRearFrameInput>)rear
                      infrared:(id<OCInfraredFrameInput>)infrared queue:(dispatch_queue_t)queue;
- (void)hardwareChanged;
@property(nonatomic,readonly) CMIOExtensionProvider *provider;
@end
