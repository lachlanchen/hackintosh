#import "FrontInput.h"

static id prop(io_object_t node,NSString *key) {
    return CFBridgingRelease(IORegistryEntryCreateCFProperty(node,(__bridge CFStringRef)key,NULL,0));
}
static io_service_t findSource(void) {
    io_iterator_t it=IO_OBJECT_NULL;
    if (IOServiceGetMatchingServices(kIOMainPortDefault,IOServiceMatching(OC_FRONT_SERVICE),&it))
        return IO_OBJECT_NULL;
    io_service_t s=IOIteratorNext(it), second=IOIteratorNext(it);
    IOObjectRelease(it);
    io_registry_entry_t pci=IO_OBJECT_NULL;
    uint32_t vendor=0x8086, device=0x9d32;
    BOOL ok=s && !second && [prop(s,@"CFBundleIdentifier") isEqual:@OC_FRONT_BUNDLE] &&
        [prop(s,@"FrontSceneABI") isEqual:@(OC_FRONT_VERSION)] &&
        !IORegistryEntryGetParentEntry(s,kIOServicePlane,&pci) && IOObjectConformsTo(pci,"IOPCIDevice") &&
        [prop(pci,@"vendor-id") isEqual:[NSData dataWithBytes:&vendor length:4]] &&
        [prop(pci,@"device-id") isEqual:[NSData dataWithBytes:&device length:4]] &&
        [prop(pci,@"pcidebug") isEqual:@"0:20:3"];
    if (pci) IOObjectRelease(pci);
    if (second) IOObjectRelease(second);
    if (!ok && s) { IOObjectRelease(s); s=IO_OBJECT_NULL; }
    return s;
}

@implementation OrchardFrontInput {
    io_connect_t _connection;
}
- (BOOL)available {
    io_service_t s=findSource();
    if (!s) return NO;
    IOObjectRelease(s);
    return YES;
}
- (IOReturn)open {
    if (_connection) return kIOReturnBusy;
    io_service_t s=findSource();
    if (!s) return kIOReturnNoDevice;
    IOReturn rc=IOServiceOpen(s,mach_task_self(),0,&_connection);
    IOObjectRelease(s);
    return rc;
}
- (IOReturn)readPacket:(OCFrontPacket *)packet length:(size_t *)length {
    if (!_connection) return kIOReturnNotOpen;
    if (!packet || !length || *length!=sizeof(*packet)) return kIOReturnBadArgument;
    return IOConnectCallStructMethod(_connection,OCFrontReadScene,NULL,0,packet,length);
}
- (void)close { if (_connection) IOServiceClose(_connection); _connection=IO_OBJECT_NULL; }
- (void)dealloc { [self close]; }
@end
