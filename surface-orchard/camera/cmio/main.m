#import "FrontProvider.h"
#include <stdio.h>
#include <string.h>

typedef struct {
    IONotificationPortRef port;
    io_iterator_t appeared, removed;
} OCFrontWatch;

static void changed(void *context,io_iterator_t iterator) {
    // Draining re-arms the iterator. Never open a camera from a discovery callback.
    io_object_t node;
    while ((node=IOIteratorNext(iterator))) IOObjectRelease(node);
    [(__bridge OrchardFrontProvider *)context hardwareChanged];
}

static void endWatch(OCFrontWatch *w) {
    if (w->port) {
        CFRunLoopSourceRef s=IONotificationPortGetRunLoopSource(w->port);
        if (s) CFRunLoopRemoveSource(CFRunLoopGetCurrent(),s,kCFRunLoopDefaultMode);
    }
    if (w->removed) IOObjectRelease(w->removed);
    if (w->appeared) IOObjectRelease(w->appeared);
    if (w->port) IONotificationPortDestroy(w->port);
    *w=(OCFrontWatch){0};
}

static BOOL beginWatch(OCFrontWatch *w,OrchardFrontProvider *provider) {
    w->port=IONotificationPortCreate(kIOMainPortDefault);
    CFRunLoopSourceRef s=w->port ? IONotificationPortGetRunLoopSource(w->port) : NULL;
    if (!s) goto fail;
    CFRunLoopAddSource(CFRunLoopGetCurrent(),s,kCFRunLoopDefaultMode);
    for (unsigned i=0;i<2;i++) {
        CFMutableDictionaryRef match=IOServiceMatching(OC_FRONT_SERVICE);
        io_iterator_t *it=i ? &w->removed : &w->appeared;
        if (!match || IOServiceAddMatchingNotification(w->port,
                i ? kIOTerminatedNotification : kIOFirstMatchNotification,match,
                changed,(__bridge void *)provider,it)!=KERN_SUCCESS) goto fail;
        changed((__bridge void *)provider,*it);
    }
    return YES;
fail:
    endWatch(w);
    return NO;
}

int main(int argc,const char **argv) {
    @autoreleasepool {
        OrchardFrontInput *input=[OrchardFrontInput new];
        OrchardRearInput *rear=[OrchardRearInput new];
        // This mode never constructs a CMIO provider, opens a user client or starts capture.
        OrchardInfraredInput *infrared=[OrchardInfraredInput new];
        if (argc==2 && !strcmp(argv[1],"--inventory")) {
            puts(input.available ? "Front scene transport: present (not opened)"
                                 : "Front scene transport: absent");
            puts(rear.available ? "Rear scene transport: present (not opened)"
                                : "Rear scene transport: absent");
            puts(infrared.available ? "Passive infrared: present (not opened)"
                                    : "Passive infrared: absent");
            return 0;
        }
        BOOL check=argc==2 && !strcmp(argv[1],"--check-discovery");
        if (argc!=1 && !check) return 2;
        dispatch_queue_t queue=dispatch_queue_create("art.lazying.orchard.front",DISPATCH_QUEUE_SERIAL);
        __attribute__((objc_precise_lifetime)) OrchardFrontProvider *source=
            [[OrchardFrontProvider alloc] initWithInput:input rear:rear infrared:infrared queue:queue];
        if (!source) return 1;
        OCFrontWatch watch={0};
        BOOL watching=beginWatch(&watch,source);
        if (check) {
            endWatch(&watch);
            dispatch_sync(queue, ^{});
            puts(watching ? "Front service arrival and removal monitors armed and released; no capture"
                          : "Front service monitoring unavailable");
            return watching ? 0 : 1;
        }
        if (!watching) NSLog(@"Front camera notifications unavailable; checking on client connection");
        [CMIOExtensionProvider startServiceWithProvider:source.provider];
        CFRunLoopRun();
        endWatch(&watch);
    }
    return 0;
}
