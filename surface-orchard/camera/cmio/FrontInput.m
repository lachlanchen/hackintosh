#import "FrontInput.h"
#import <Security/Security.h>

static BOOL productionCode(SecCodeRef code) {
    CFDictionaryRef info=NULL;
    if (!code || SecCodeCopySigningInformation(code,kSecCSDynamicInformation,&info)!=errSecSuccess)
        return NO;
    NSDictionary *state=CFBridgingRelease(info);
    unsigned status=[state[(__bridge NSString *)kSecCodeInfoStatus] unsignedIntValue];
    unsigned flags=[state[(__bridge NSString *)kSecCodeInfoFlags] unsignedIntValue];
    return (status&kSecCodeStatusValid) && !(status&kSecCodeStatusDebugged) &&
           (flags&kSecCodeSignatureRuntime) && !(flags&kSecCodeSignatureAdhoc);
}

static id prop(io_object_t node,NSString *key) {
    return CFBridgingRelease(IORegistryEntryCreateCFProperty(node,(__bridge CFStringRef)key,NULL,0));
}
static NSString *team(SecCodeRef code) {
    CFDictionaryRef info=NULL;
    if (!code || SecCodeCopySigningInformation(code,kSecCSSigningInformation,&info)!=errSecSuccess)
        return nil;
    NSDictionary *values=CFBridgingRelease(info);
    id name=values[(__bridge NSString *)kSecCodeInfoTeamIdentifier];
    return [name isKindOfClass:NSString.class] ? name : nil;
}
BOOL OCInfraredViewer(pid_t pid,NSString *signingID) {
    if (pid<=0 || ![signingID isEqual:@"art.lazying.orchard-camera-viewer"]) return NO;
    SecCodeRef current=NULL,viewer=NULL;
    SecRequirementRef requirement=NULL;
    NSDictionary *where=@{(__bridge NSString *)kSecGuestAttributePid:@(pid)};
    BOOL ok=SecCodeCopySelf(kSecCSDefaultFlags,&current)==errSecSuccess &&
        SecCodeCopyGuestWithAttributes(NULL,(__bridge CFDictionaryRef)where,kSecCSDefaultFlags,&viewer)==errSecSuccess &&
        SecRequirementCreateWithString(CFSTR("anchor apple generic and identifier \"art.lazying.orchard-camera-viewer\""),
                                       kSecCSDefaultFlags,&requirement)==errSecSuccess &&
        SecCodeCheckValidity(viewer,kSecCSDefaultFlags,requirement)==errSecSuccess &&
        productionCode(current) && productionCode(viewer);
    if (ok) {
        NSString *owner=team(current);
        ok=owner.length>0 && [owner isEqualToString:team(viewer)];
    }
    if (requirement) CFRelease(requirement);
    if (current) CFRelease(current);
    if (viewer) CFRelease(viewer);
    return ok;
}
static BOOL number(id value,unsigned expected) {
    return [value isKindOfClass:NSNumber.class] &&
           CFGetTypeID((__bridge CFTypeRef)value)==CFNumberGetTypeID() &&
           !CFNumberIsFloatType((__bridge CFNumberRef)value) && [value isEqual:@(expected)];
}
BOOL OCRearSourceSupported(id abi,id rate,id packed,id pattern) {
    return number(abi,OC_REAR_VERSION) && number(rate,OCRearRate) &&
           packed==(__bridge id)kCFBooleanTrue && !pattern;
}
BOOL OCInfraredSourceSupported(id abi,id marker,id packed) {
    const uint8_t present=1;
    return number(abi,OC_IR_VERSION) && packed==(__bridge id)kCFBooleanTrue &&
           [marker isEqual:[NSData dataWithBytes:&present length:1]];
}
static BOOL permitted(io_service_t s) {
    id until=prop(s,@"InfraredPreviewDeadlineUS");
    const uint64_t now=clock_gettime_nsec_np(CLOCK_UPTIME_RAW)/1000;
    return [until isKindOfClass:NSNumber.class] &&
           CFGetTypeID((__bridge CFTypeRef)until)==CFNumberGetTypeID() &&
           !CFNumberIsFloatType((__bridge CFNumberRef)until) &&
           [until unsignedLongLongValue]>now && [until unsignedLongLongValue]-now<=30000000 &&
           [prop(s,@"InfraredPreviewStatus") isEqual:@"armed"] &&
           [prop(s,@"InfraredPatternStatus") isEqual:@"OV7251 vertical bars verified"];
}
static io_service_t findSource(BOOL rear,BOOL infrared) {
    io_iterator_t it=IO_OBJECT_NULL;
    if (IOServiceGetMatchingServices(kIOMainPortDefault,IOServiceMatching(OC_FRONT_SERVICE),&it))
        return IO_OBJECT_NULL;
    io_service_t s=IOIteratorNext(it), second=IOIteratorNext(it);
    IOObjectRelease(it);
    io_registry_entry_t pci=IO_OBJECT_NULL;
    uint32_t vendor=0x8086, device=0x9d32;
    BOOL ok=s && !second && [prop(s,@"CFBundleIdentifier") isEqual:@OC_FRONT_BUNDLE] &&
        number(prop(s,@"FrontSceneABI"),OC_FRONT_VERSION) &&
        !IORegistryEntryGetParentEntry(s,kIOServicePlane,&pci) && IOObjectConformsTo(pci,"IOPCIDevice") &&
        [prop(pci,@"vendor-id") isEqual:[NSData dataWithBytes:&vendor length:4]] &&
        [prop(pci,@"device-id") isEqual:[NSData dataWithBytes:&device length:4]] &&
        [prop(pci,@"pcidebug") isEqual:@"0:20:3"];
    if (ok && rear) {
        ok=OCRearSourceSupported(prop(s,@"RearSceneABI"),prop(s,@"RearContinuousRate"),
                                 prop(s,@"FrontPackedField"),prop(s,@"RearPatternStatus"));
    }
    if (ok && infrared)
        ok=!rear && OCInfraredSourceSupported(prop(s,@"InfraredPreviewABI"),
                       prop(pci,@"orchard,passive-preview"),prop(s,@"FrontPackedField"));
    if (pci) IOObjectRelease(pci);
    if (second) IOObjectRelease(second);
    if (!ok && s) { IOObjectRelease(s); s=IO_OBJECT_NULL; }
    return s;
}

@implementation OrchardSceneInput {
@protected
    io_connect_t _connection;
    SecCodeRef _code;
    BOOL _continuous;
}
- (BOOL)rear { return [self conformsToProtocol:@protocol(OCRearFrameInput)]; }
- (BOOL)infrared { return [self conformsToProtocol:@protocol(OCInfraredFrameInput)]; }
- (BOOL)available {
    io_service_t s=findSource(self.rear,self.infrared);
    if (!s) return NO;
    IOObjectRelease(s);
    return YES;
}
- (unsigned)videoRate {
    io_service_t s=findSource(self.rear,self.infrared);
    if (!s) return 0;
    if (self.infrared) { IOObjectRelease(s); return 1; }
    if (self.rear) { IOObjectRelease(s); return OCRearRate; }
    BOOL warmed=[prop(s,@"FrontSceneWarmup") isEqual:@3];
    BOOL burst=[prop(s,@"FrontBurstCount") isEqual:@(OCFrontCount)];
    BOOL live=[prop(s,@"FrontContinuousRate") isEqual:@(OCFrontLiveRate)];
    IOObjectRelease(s);
    if (warmed && live) return OCFrontLiveRate;
    return warmed ? (burst ? OCFrontRate : 2) : 0;
}
- (IOReturn)open {
    if (_connection) return kIOReturnBusy;
    io_service_t s=findSource(self.rear,self.infrared);
    if (!s) return kIOReturnNoDevice;
    if (self.infrared && !permitted(s)) { IOObjectRelease(s); return kIOReturnNotReady; }
    SecRequirementRef requirement=NULL;
    _continuous=[prop(s,@"FrontSceneWarmup") isEqual:@3] &&
                [prop(s,@"FrontContinuousRate") isEqual:@(OCFrontLiveRate)];
    IOReturn rc=kIOReturnNotPrivileged;
    if (SecCodeCopySelf(kSecCSDefaultFlags,&_code)==errSecSuccess &&
        SecRequirementCreateWithString(CFSTR("anchor apple generic and identifier \"art.lazying.orchard-camera-viewer.front\""),
                                       kSecCSDefaultFlags,&requirement)==errSecSuccess &&
        SecCodeCheckValidity(_code,kSecCSDefaultFlags,requirement)==errSecSuccess && productionCode(_code))
        rc=IOServiceOpen(s,mach_task_self(),self.infrared ? OCIRConnection :
                         (self.rear ? OCRearConnection : 0),&_connection);
    if (requirement) CFRelease(requirement);
    IOObjectRelease(s);
    if (rc) [self close];
    return rc;
}
- (void)close {
    _continuous=NO;
    if (_connection) IOServiceClose(_connection);
    _connection=IO_OBJECT_NULL;
    if (_code) { CFRelease(_code); _code=NULL; }
}
- (void)dealloc { [self close]; }
@end

@implementation OrchardFrontInput
- (IOReturn)readPacket:(OCFrontPacket *)packet length:(size_t *)length {
    if (!_connection) return kIOReturnNotOpen;
    if (!packet || !length || *length!=sizeof(*packet)) return kIOReturnBadArgument;
    if (!productionCode(_code)) return kIOReturnNotPrivileged;
    return IOConnectCallStructMethod(_connection,_continuous?OCFrontReadLive:OCFrontReadScene,NULL,0,packet,length);
}
- (IOReturn)readBurst:(OCFrontBurst *)burst length:(size_t *)length {
    if (!_connection) return kIOReturnNotOpen;
    if (!burst || !length || *length!=sizeof(*burst)) return kIOReturnBadArgument;
    if (!productionCode(_code)) return kIOReturnNotPrivileged;
    return IOConnectCallStructMethod(_connection,OCFrontReadBurst,NULL,0,burst,length);
}
@end

@implementation OrchardRearInput
- (IOReturn)readRearPacket:(OCRearPacket *)packet length:(size_t *)length {
    if (!_connection) return kIOReturnNotOpen;
    if (!packet || !length || *length!=sizeof(*packet)) return kIOReturnBadArgument;
    if (!productionCode(_code)) return kIOReturnNotPrivileged;
    return IOConnectCallStructMethod(_connection,OCRearReadLive,NULL,0,packet,length);
}
@end

@implementation OrchardInfraredInput
- (BOOL)armed {
    io_service_t s=findSource(NO,YES);
    if (!s) return NO;
    BOOL ready=permitted(s);
    IOObjectRelease(s);
    return ready;
}
- (IOReturn)readPreview:(OCInfraredPacket *)packet length:(size_t *)length {
    if (!_connection) return kIOReturnNotOpen;
    if (!packet || !length || *length!=sizeof(*packet)) return kIOReturnBadArgument;
    if (!productionCode(_code)) return kIOReturnNotPrivileged;
    return IOConnectCallStructMethod(_connection,OCIRReadPreview,NULL,0,packet,length);
}
@end
