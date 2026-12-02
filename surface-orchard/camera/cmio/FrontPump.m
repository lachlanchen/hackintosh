#import "FrontPump.h"
#include <time.h>
#include <string.h>

@implementation OrchardFrontPump {
    id<OCFrameInput> _input;
    OCFrameSink _sink;
    OrchardFrontSamples *_samples;
    OCFrontPacket *_packet;
    uint64_t _lastSeq, _lastNS;
    NSUInteger _users;
    BOOL _dropped, _opened;
}
- (instancetype)initWithInput:(id<OCFrameInput>)input sink:(OCFrameSink)sink {
    if (!(self=[super init])) return nil;
    _input=input; _sink=[sink copy]; _samples=[OrchardFrontSamples new];
    _packet=calloc(1,sizeof(*_packet));
    return _input && _sink && _samples && _packet ? self : nil;
}
- (CMVideoFormatDescriptionRef)format { return _samples.format; }
- (IOReturn)start {
    if (!_opened) {
        if (_users) return kIOReturnNotReady;
        IOReturn rc=[_input open];
        if (rc) return rc;
        _opened=YES; _lastSeq=0; _lastNS=clock_gettime_nsec_np(CLOCK_UPTIME_RAW); _dropped=NO;
    }
    ++_users; return kIOReturnSuccess;
}
- (void)endInput {
    if (_opened) { [_input close]; _opened=NO; }
    if (_packet) memset_s(_packet,sizeof(*_packet),0,sizeof(*_packet));
}
- (void)stop { if (_users && !--_users) [self endInput]; }
- (void)invalidate { _users=0; [self endInput]; }
- (void)dealloc { [self invalidate]; free(_packet); }
- (IOReturn)tick {
    if (!_opened || !_users) return kIOReturnNotOpen;
    size_t n=sizeof(*_packet);
    IOReturn rc=[_input readPacket:_packet length:&n];
    if (rc || !oc_front_valid(_packet,n,clock_gettime_nsec_np(CLOCK_UPTIME_RAW),_lastSeq,_lastNS)) {
        [self endInput]; // Never retry an uncertain sensor shutdown or deliver stale bytes.
        return rc ? rc : kIOReturnBadMessageID;
    }
    OCFrontHeader h=_packet->header;
    BOOL gap=_lastSeq && h.sequence!=_lastSeq+1;
    CMSampleBufferRef frame=[_samples copySample:_packet->raw length:OCFrontBytes
                                         atTime:CMTimeMake((int64_t)h.hostNS,1000000000)];
    memset_s(_packet,sizeof(*_packet),0,sizeof(*_packet));
    _lastSeq=h.sequence; _lastNS=h.hostNS;
    if (!frame) { _dropped=YES; return kIOReturnSuccess; }
    _sink(frame,(_dropped || gap) ? CMIOExtensionStreamDiscontinuityFlagSampleDropped :
                                     CMIOExtensionStreamDiscontinuityFlagNone,h.hostNS);
    _dropped=NO; CFRelease(frame); return kIOReturnSuccess;
}
@end
