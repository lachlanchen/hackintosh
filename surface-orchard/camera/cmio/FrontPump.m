#import "FrontPump.h"
#include <os/log.h>
#include <time.h>
#include <string.h>

@implementation OrchardFrontPump {
    id<OCSceneSource> _input;
    OCFrameSink _sink;
    OrchardFrontSamples *_samples;
    OCFrontPacket *_packet;
    OCRearPacket *_rear;
    OCInfraredPacket *_infrared;
    OCFrontBurst *_pending, *_ready;
    dispatch_queue_t _capture;
    dispatch_group_t _flight;
    IOReturn _readStatus;
    unsigned _position, _busyTicks, _missingSamples;
    BOOL _reading;
    uint64_t _lastSeq, _lastNS;
    NSUInteger _users;
    BOOL _dropped, _opened;
}
- (instancetype)initWithInput:(id<OCSceneSource>)input sink:(OCFrameSink)sink {
    if (!(self=[super init])) return nil;
    BOOL rear=[input conformsToProtocol:@protocol(OCRearFrameInput)];
    BOOL infrared=[input conformsToProtocol:@protocol(OCInfraredFrameInput)];
    if (rear+infrared+[input conformsToProtocol:@protocol(OCFrameInput)]!=1) return nil;
    _input=input; _sink=[sink copy];
    _samples=infrared ? [[OrchardFrontSamples alloc] initForInfrared] :
                        [[OrchardFrontSamples alloc] initForRear:rear];
    _videoRate=[input videoRate];
    if (infrared) {
        if (_videoRate!=1) return nil;
        _infrared=calloc(1,sizeof(*_infrared));
        return _sink && _samples && _infrared ? self : nil;
    }
    if (rear) {
        if (_videoRate!=OCRearRate) return nil;
        _rear=calloc(1,sizeof(*_rear));
        return _sink && _samples && _rear ? self : nil;
    }
    if (_videoRate==OCFrontRate) {
        _ready=calloc(1,sizeof(*_ready));
        _pending=calloc(1,sizeof(*_pending));
        _flight=dispatch_group_create();
        _capture=dispatch_queue_create("art.lazying.orchard.front.read",DISPATCH_QUEUE_SERIAL);
        if (!_ready || !_pending || !_flight || !_capture) return nil;
    }
    _packet=calloc(1,sizeof(*_packet));
    return _input && _sink && _samples && _packet ? self : nil;
}
- (CMVideoFormatDescriptionRef)format { return _samples.format; }
- (BOOL)enhanced { return _samples.enhanced; }
- (void)setEnhanced:(BOOL)value { _samples.enhanced=value; }
- (BOOL)mirrored { return _samples.mirrored; }
- (void)setMirrored:(BOOL)value { _samples.mirrored=value; }
- (void)prefetch {
    // At most one in-flight read. Only consume its memory after group completion.
    _reading=YES;
    dispatch_group_enter(_flight);
    dispatch_async(_capture,^{
        size_t n=sizeof(*self->_pending);
        IOReturn rc=[(id<OCFrameInput>)self->_input readBurst:self->_pending length:&n];
        if (!rc && !oc_front_burst_valid(self->_pending,n,clock_gettime_nsec_np(CLOCK_UPTIME_RAW)))
            rc=kIOReturnBadMessageID;
        self->_readStatus=rc;
        dispatch_group_leave(self->_flight);
    });
}
- (IOReturn)start {
    if (_infrared && (_users || ![(id<OCInfraredFrameInput>)_input armed])) return kIOReturnNotReady;
    if (!_opened) {
        if (_users || [_input videoRate]!=_videoRate) return kIOReturnNotReady;
        IOReturn rc=[_input open];
        if (rc) return rc;
        _opened=YES; _lastSeq=0; _lastNS=clock_gettime_nsec_np(CLOCK_UPTIME_RAW); _dropped=NO;
        _busyTicks=_missingSamples=0;
        if (_flight) { _position=OCFrontCount; [self prefetch]; }
    }
    ++_users; return kIOReturnSuccess;
}
- (void)endInput {
    [_samples resetBalance];
    if (_reading) { dispatch_group_wait(_flight,DISPATCH_TIME_FOREVER); _reading=NO; }
    if (_opened) { [_input close]; _opened=NO; }
    if (_pending) memset_s(_pending,sizeof(*_pending),0,sizeof(*_pending));
    if (_ready) memset_s(_ready,sizeof(*_ready),0,sizeof(*_ready));
    if (_packet) memset_s(_packet,sizeof(*_packet),0,sizeof(*_packet));
    if (_rear) memset_s(_rear,sizeof(*_rear),0,sizeof(*_rear));
    if (_infrared) memset_s(_infrared,sizeof(*_infrared),0,sizeof(*_infrared));
}
- (void)stop { if (_users && !--_users) [self endInput]; }
- (void)invalidate { _users=0; [self endInput]; }
- (void)dealloc { [self invalidate]; free(_packet); free(_rear); free(_infrared); free(_ready); free(_pending); }
- (IOReturn)preview {
    size_t n=sizeof(*_infrared);
    IOReturn rc=[(id<OCInfraredFrameInput>)_input readPreview:_infrared length:&n];
    const uint64_t ns=_infrared->header.hostNS;
    const uint64_t now=clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    CMSampleBufferRef frame=NULL;
    if (!rc && ns>_lastNS && oc_ir_preview_valid(_infrared,n,now))
        frame=[_samples copySample:_infrared->raw length:OCIRBytes atTime:CMTimeMake(ns,NSEC_PER_SEC)];
    [self endInput]; // close the user client and wipe private RAW10 before delivery
    if (!frame) return rc ? rc : kIOReturnBadMessageID;
    _sink(frame,CMIOExtensionStreamDiscontinuityFlagNone,ns);
    CFRelease(frame);
    return kIOReturnSuccess;
}
- (IOReturn)tick { return [self tickForExpirations:1]; }
- (IOReturn)tickForExpirations:(unsigned long)expirations {
    if (!_opened || !_users) return kIOReturnNotOpen;
    if (!expirations) return kIOReturnSuccess;
    if (_infrared) return [self preview];
    // Live sequence counts reads, not timer periods. Dispatch can coalesce
    // several periods while a client is slow. Read once, never catch up.
    if (!_flight && _lastSeq && expirations>1) _dropped=YES;
    size_t n=_rear ? sizeof(*_rear) : sizeof(*_packet);
    IOReturn rc=kIOReturnSuccess;
    if (_flight) {
        if (_position==OCFrontCount) {
            if (dispatch_group_wait(_flight,DISPATCH_TIME_NOW)) {
                if (_lastSeq) _dropped=YES;
                return kIOReturnSuccess;
            }
            _reading=NO;
            if (_readStatus) { [self endInput]; return _readStatus; }
            OCFrontBurst *tmp=_ready; _ready=_pending; _pending=tmp;
            _position=0;
        }
        OCFrontPacket *next=&_ready->frames[_position++];
        memcpy(_packet,next,n);
        memset_s(next,n,0,n);
    } else if (_rear) rc=[(id<OCRearFrameInput>)_input readRearPacket:_rear length:&n];
    else rc=[(id<OCFrameInput>)_input readPacket:_packet length:&n];
    uint64_t now=clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    // readLive returns Busy only before taking its lock, before exposure.
    // Skip at most two timer slots on the existing client; never reopen it,
    // replay pixels, or extend the driver's 300 ms idle watchdog.
    if (rc==kIOReturnBusy && (_rear || _videoRate==OCFrontLiveRate) &&
        _busyTicks<2 && now>=_lastNS && now-_lastNS<150*NSEC_PER_MSEC) {
        if (_rear) memset_s(_rear,sizeof(*_rear),0,sizeof(*_rear));
        else memset_s(_packet,sizeof(*_packet),0,sizeof(*_packet));
        ++_busyTicks;
        _dropped=YES;
        return kIOReturnSuccess;
    }
    if (rc || !(_rear ? oc_rear_valid(_rear,n,now,_lastSeq,_lastNS) :
                         oc_front_valid(_packet,n,now,_lastSeq,_lastNS))) {
        os_log_error(OS_LOG_DEFAULT,"Orchard color stream ended: read=%{public}x", (unsigned)rc);
        [self endInput]; // Never retry an uncertain sensor shutdown or deliver stale bytes.
        return rc ? rc : kIOReturnBadMessageID;
    }
    _busyTicks=0;
    OCFrontHeader h=_rear ? _rear->header : _packet->header;
    if (_flight && _position==2) [self prefetch];
    BOOL gap=_lastSeq && h.sequence!=_lastSeq+1;
    if (gap || (_lastSeq && h.hostNS-_lastNS>NSEC_PER_SEC)) [_samples resetBalance];
    CMSampleBufferRef frame=[_samples copySample:(_rear ? _rear->raw : _packet->raw) length:h.payloadBytes
                                         atTime:CMTimeMake((int64_t)h.hostNS,1000000000)];
    if (_rear) memset_s(_rear,sizeof(*_rear),0,sizeof(*_rear));
    else memset_s(_packet,sizeof(*_packet),0,sizeof(*_packet));
    _lastSeq=h.sequence; _lastNS=h.hostNS;
    if (!frame) {
        if (_missingSamples<_videoRate && ++_missingSamples==_videoRate)
            os_log_error(OS_LOG_DEFAULT,"Orchard color stream: sustained sample allocation or conversion failure");
        _dropped=YES;
        return kIOReturnSuccess;
    }
    _missingSamples=0;
    _sink(frame,(_dropped || gap) ? CMIOExtensionStreamDiscontinuityFlagSampleDropped :
                                     CMIOExtensionStreamDiscontinuityFlagNone,h.hostNS);
    _dropped=NO; CFRelease(frame); return kIOReturnSuccess;
}
@end
