// One foreground CoreWLAN request for an already published Marvell service.
// No root helper, scan, connection command, saved network or fallback port.
#import <CoreWLAN/CoreWLAN.h>
#import <Foundation/Foundation.h>
#import <IOKit/IOKitLib.h>
#include <errno.h>
#include <net/if.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct {
    uint64_t controller, port, station;
    unsigned index;
} Identity;

static uint64_t number(const char *arg) {
    if (!*arg || *arg == '0' || strspn(arg, "0123456789") != strlen(arg)) return 0;
    errno = 0;
    unsigned long long value = strtoull(arg, NULL, 10);
    return errno ? 0 : value;
}

static id property(io_object_t obj, CFStringRef key) {
    return CFBridgingRelease(IORegistryEntryCreateCFProperty(obj, key, kCFAllocatorDefault, 0));
}

static BOOL matches(NSString *name, Identity ids) {
    if (if_nametoindex(name.UTF8String) != ids.index) return NO;
    io_service_t card = IOServiceGetMatchingService(kIOMainPortDefault,
                                                     IORegistryEntryIDMatching(ids.controller));
    if (!card) return NO;
    io_iterator_t it = IO_OBJECT_NULL;
    BOOL ok = IOObjectConformsTo(card, "MarvellW8897Controller") &&
              !property(card, CFSTR("OrchardNoticeError")) &&
              !property(card, CFSTR("OrchardStationStopped")) &&
              [property(card, CFSTR("OrchardStationMapper")) isEqual:@"device-v1"] &&
              IORegistryEntryGetChildIterator(card, kIOServicePlane, &it) == KERN_SUCCESS;
    unsigned ports = 0, stations = 0;
    if (ok) {
        io_object_t child;
        while ((child = IOIteratorNext(it))) {
            uint64_t entry = 0;
            if (IORegistryEntryGetRegistryEntryID(child, &entry) != KERN_SUCCESS) ok = NO;
            if (IOObjectConformsTo(child, "OrchardPort")) {
                ++ports;
                ok = ok && entry == ids.port && [property(child, CFSTR("BSD Name")) isEqual:name] &&
                     [property(child, CFSTR("OrchardStationReady")) isEqual:@YES];
            } else if (IOObjectConformsTo(child, "OrchardInfra")) {
                ++stations;
                ok = ok && entry == ids.station && [property(child, CFSTR("IOInterfaceName")) isEqual:name];
            }
            IOObjectRelease(child);
        }
        ok = ok && IOIteratorIsValid(it);
    }
    if (it) IOObjectRelease(it);
    IOObjectRelease(card);
    return ok && ports == 1 && stations == 1;
}

static BOOL ready(CWWiFiClient *client, CWInterface *port, NSString *name, Identity ids) {
    return [client.interfaceNames isEqual:@[name]] && [port.interfaceName isEqual:name] &&
           port.serviceActive && matches(name, ids);
}

int main(int argc, const char **argv) {
    @autoreleasepool {
        const BOOL probe = argc > 1 && !strcmp(argv[1], "--ready");
        if (probe && argc != 7) return 77;
        if (probe) { ++argv; --argc; }
        if ((argc != 5 && argc != 6) || !getuid() || getuid() != geteuid()) return 77;
        NSString *name = [NSString stringWithUTF8String:argv[1]];
        Identity ids = {number(argv[2]), number(argv[3]), number(argv[4]), if_nametoindex(argv[1])};
        if (argc == 6 && number(argv[5]) != ids.index) return 77;
        if (![name hasPrefix:@"en"] || [name isEqual:@"en1"] || !ids.index || !ids.controller ||
            !ids.port || !ids.station || ids.controller == ids.port || ids.controller == ids.station ||
            ids.station == ids.port || !matches(name, ids)) return 77;
        CWWiFiClient *client = [CWWiFiClient sharedWiFiClient];
        if (probe) {
            // The BSD port can precede CoreWLAN registration. Wait only for
            // this service, without spending the single power request.
            for (unsigned i = 0, active = 0; i < 32; ++i) {
                if (!matches(name, ids)) return 77;
                NSArray *names = client.interfaceNames;
                if (names.count && ![names isEqual:@[name]]) return 77;
                CWInterface *candidate = names.count ? [client interfaceWithName:name] : nil;
                if (candidate && ![candidate.interfaceName isEqual:name]) return 77;
                active = candidate && ready(client, candidate, name, ids) ? active + 1 : 0;
                if (active == 2) return 0;
                usleep(250000);
            }
            return 77;
        }
        CWInterface *port = [client interfaceWithName:name];
        if (!ready(client, port, name, ids)) return 77;
        BOOL initial = port.powerOn;
        if (!ready(client, port, name, ids)) return 77;
        if (!initial && !port.powerOn) {
            NSError *error = nil;
            if (![port setPower:YES error:&error]) {
                fprintf(stderr, "CoreWLAN refused Wi-Fi power (%ld).\n", (long)error.code);
                return 77;
            }
            puts("Requested Apple Wi-Fi power once.");
        } else {
            puts("Already powered. No change requested.");
        }
        for (unsigned i = 0, on = 0; i < 24; ++i) {
            if (!ready(client, port, name, ids)) return 77;
            on = port.powerOn ? on + 1 : 0;
            if (on == 2) return 0;
            usleep(200000);
        }
        return 77;
    }
}
