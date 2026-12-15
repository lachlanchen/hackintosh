// SPDX-License-Identifier: MIT
#include <assert.h>
#include <unistd.h>
#include "../gpu/gp106/QualificationReport.h"
#include "../radio/mapper/RadioReport.h"

// No IOKit symbols are linked by this fixture.
typedef uint32_t io_service_t;
enum { gpuPort = 1, radioPort = 2 };
static struct {
    unsigned pass, absentIndex, inspection, posts;
    unsigned failPass, failCheck, failInspection;
    bool local, root, accepted, published;
    RadioReport initial;
    NSDictionary *receipt;
} test;

static void reset(NSDictionary *receipt) {
    test = (typeof(test)){.local = true, .root = true, .accepted = true, .published = true,
                          .initial = RadioWaiting, .receipt = receipt};
}

static bool available(unsigned which) {
    return test.failPass != test.pass || test.failCheck != which;
}
static bool recordedTable(void) {
    ++test.pass;
    test.absentIndex = 0;
    return available(1);
}
static bool allowedBoot(void) { return available(2); }
static bool fallbackReady(void) { return available(3); }

static bool absent(const char *name) {
    const char *names[] = {"MarvellW8897Controller", "OrchardFrontVideo",
                           "OrchardCameraUserClient", "OrchardFrontVideoClient"};
    assert(test.absentIndex < 4 && !strcmp(name, names[test.absentIndex]));
    return available(4 + test.absentIndex++);
}
static bool sameService(const char *name, io_service_t port) {
    assert((port == gpuPort && !strcmp(name, "OrchardGP106Qualification")) ||
           (port == radioPort && !strcmp(name, "OrchardRadioQualification")));
    return available(port == gpuPort ? 8 : 10);
}
static QualificationReport snapshot(io_service_t gpu) {
    assert(gpu == gpuPort);
    return available(9) ? report(test.receipt) : Stop;
}
static RadioReport inspectRadio(io_service_t radio) {
    assert(radio == radioPort);
    const uint32_t one = 1, zero = 0;
    bool done = test.initial == RadioReleased || (test.posts && test.published);
    NSString *state = done ? @"host-span-checked-and-released" : @"waiting-for-local-request";
    if (++test.inspection == test.failInspection) state = @"checking";
    NSDictionary *driver = @{@"OrchardRadioMapPolicy": @"host-only-v1",
                             @"OrchardRadioMapState": state, @"IOPCIUseDeviceMapper": @YES};
    NSMutableDictionary *pci = [@{@"pcidebug": @"1:0:0",
        @"orchard,8897-map-trial": [NSData dataWithBytes:&one length:1]} mutableCopy];
    if (!done) pci[@"iommu-selection"] = [NSData dataWithBytes:&zero length:4];
    return radioReport(driver, pci);
}
static int submit(io_service_t port, CFStringRef key, CFTypeRef value) {
    assert(port == radioPort && CFEqual(key, CFSTR("Check8897HostMapping")));
    assert(value == kCFBooleanTrue && test.pass == 2 && test.inspection == 2 && !test.posts);
    assert(test.root && test.local && test.initial == RadioWaiting && report(test.receipt) == Released);
    ++test.posts;
    return test.accepted ? 0 : 1;
}
#define geteuid() (!test.root)
#define isatty(fd) ((fd) == STDIN_FILENO && test.local)
#define IORegistryEntrySetCFProperty submit
#define puts(line) ((void)(line))
#include "../radio/mapper/RadioAction.inc"
#undef puts

static void exercise(NSDictionary *receipt) {
    reset(receipt);
    assert(!run(gpuPort, radioPort, false) && !test.posts);
    reset(receipt);
    assert(!run(gpuPort, radioPort, true) && test.posts == 1 && test.inspection == 3);
    reset(receipt);
    test.initial = RadioReleased;
    assert(!run(gpuPort, radioPort, false) && !test.posts);
    assert(run(gpuPort, radioPort, true) == 77 && !test.posts);
    for (unsigned pass = 1; pass <= 3; ++pass) {
        for (unsigned i = 1; i <= 10; ++i) {
            reset(receipt);
            test.failPass = pass;
            test.failCheck = i;
            assert(run(gpuPort, radioPort, true) == (pass < 3 ? 77 : 1));
            assert(test.posts == (pass == 3));
        }
        reset(receipt);
        test.failInspection = pass;
        assert(run(gpuPort, radioPort, true) == (pass < 3 ? 77 : 1));
        assert(test.posts == (pass == 3));
    }
    reset(receipt);
    test.root = false;
    assert(run(gpuPort, radioPort, true) == 77 && !test.posts);
    reset(receipt);
    test.local = false;
    assert(run(gpuPort, radioPort, true) == 77 && !test.posts);
    reset(receipt);
    test.accepted = false;
    assert(run(gpuPort, radioPort, true) == 1 && test.posts == 1);
    reset(receipt);
    test.published = false;
    assert(run(gpuPort, radioPort, true) == 1 && test.posts == 1);
}

int main(void) {
    @autoreleasepool {
        NSMutableDictionary *d = [@{
            @"OrchardApertureState": @"GP106-identified", @"OrchardBAR0Check": @"physical-confirmed",
            @"OrchardTrainingMemoryState": @"training-memory-prepared-and-released",
            @"OrchardPCICommand": @0, @"OrchardPCIDState": @0, @"OrchardBoot0": @0x136000a1,
            @"OrchardDecodeEnableIssued": @YES, @"OrchardDecodeRestored": @YES,
            @"OrchardTrainingMemoryStatus": @0, @"OrchardVRAMMiB": @6144,
            @"OrchardAddressableMiB": @5760, @"OrchardCapacityState": @"size-confirmed-and-released",
#ifdef ORCHARD_INVENTORY_ONLY
            @"OrchardAperturePolicy": @"inventory-v1",
            @"OrchardCopyMask": @4, @"OrchardUnsharedMask": @4
#else
            @"OrchardAperturePolicy": @"capacity-v1"
#endif
        } mutableCopy];
        exercise(d);
        for (NSString *field in d.allKeys) {
            id value = d[field];
            [d removeObjectForKey:field];
            reset(d);
            assert(run(gpuPort, radioPort, true) == 77 && !test.posts);
            d[field] = value;
        }
        NSString *policy = d[@"OrchardAperturePolicy"];
        for (NSString *other in @[@"capacity-v1", @"inventory-v1", @"physical-v2"]) {
            if ([policy isEqual:other]) continue;
            reset(d);
            d[@"OrchardAperturePolicy"] = other;
            assert(run(gpuPort, radioPort, true) == 77 && !test.posts);
        }
        d[@"OrchardAperturePolicy"] = policy;
        [d removeObjectsForKeys:@[@"OrchardVRAMMiB", @"OrchardAddressableMiB",
                                  @"OrchardCopyMask", @"OrchardUnsharedMask"]];
        for (NSString *state in @[@"waiting-for-local-request", @"init-needed-and-released",
                                  @"unknown-table-and-released"]) {
            d[@"OrchardCapacityState"] = state;
            reset(d);
            assert(run(gpuPort, radioPort, true) == 77 && !test.posts);
        }
        puts("Radio helper: 33 interruptions, release, replay, policy and local-terminal checks. Host only.");
    }
    return 0;
}
