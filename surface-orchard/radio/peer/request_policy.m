// SPDX-License-Identifier: GPL-2.0-only
// No service open. No policy value, frequency or command body from userland.
#include "../../gpu/gp106/RequestDesktop.h"
#include "../../fusion/ServiceAbsence.h"
#import <IOKit/kext/KextManager.h>

static NSString *const bundle=@"brainworks.driver.MarvellW8897";

static bool observer(void) {
    NSDictionary *drivers=CFBridgingRelease(KextManagerCopyLoadedKextInfo(
        (__bridge CFArrayRef)@[bundle],(__bridge CFArrayRef)@[@"OSBundleUUID"]));
    NSDictionary *radio=drivers[bundle];
    if (![radio isKindOfClass:NSDictionary.class]) return false;
    NSData *uuid=radio[@"OSBundleUUID"];
    if (![uuid isKindOfClass:NSData.class] || uuid.length!=16) return false;
    NSUUID *idNumber=[[NSUUID alloc] initWithUUIDBytes:uuid.bytes];
    return [idNumber.UUIDString isEqualToString:@"405B7F38-073C-362A-ADEC-1C4A0C2BFF0D"];
}

// The worker is an unpublished direct child. Reject a replacement or a
// second worker even if its parent service name happens to match.
static io_service_t worker(io_service_t card) {
    io_iterator_t children=0;
    if (!card || IORegistryEntryGetChildIterator(card,kIOServicePlane,&children)!=KERN_SUCCESS || !children)
        return 0;
    io_service_t value,found=0;
    unsigned count=0;
    while ((value=IOIteratorNext(children))) {
        if (IOObjectConformsTo(value,"OrchardPeerPump") && ++count==1) found=value;
        else IOObjectRelease(value);
    }
    if (found && (count!=1 || !IOIteratorIsValid(children))) {
        IOObjectRelease(found);
        found=0;
    }
    IOObjectRelease(children);
    return found;
}

static bool number(io_service_t card, CFStringRef key, unsigned n) {
    id value=property(card,key);
    return [value isKindOfClass:NSNumber.class] &&
        CFGetTypeID((__bridge CFTypeRef)value)==CFNumberGetTypeID() && [value isEqual:@(n)];
}

static bool ready(io_service_t card,io_service_t pump) {
    if (!card || !pump || !observer() || !recordedTable() || !allowedBoot() || !fallbackReady() ||
        !serviceAbsent("OrchardRadioQualification") || !serviceAbsent("OrchardFrontVideoClient") ||
        !serviceAbsent("OrchardCameraUserClient")) return false;
    io_service_t again=uniqueService("MarvellW8897Controller"), child=worker(again);
    bool same=again && child && IOObjectIsEqualTo(again,card) && IOObjectIsEqualTo(pump,child);
    if (again) IOObjectRelease(again);
    if (child) IOObjectRelease(child);
    return same && [property(card,CFSTR("CFBundleIdentifier")) isEqual:bundle] &&
        [property(card,CFSTR("OrchardBootPolicy")) isEqual:@"independent-ac-v1"] &&
        [property(card,CFSTR("OrchardBootStage")) isEqual:@"initializing"] &&
        [property(card,CFSTR("OrchardStationMapper")) isEqual:@"device-v1"] &&
        property(card,CFSTR("IOPCIUseDeviceMapper"))==(__bridge id)kCFBooleanTrue &&
        property(card,CFSTR("OrchardNativePort"))==(__bridge id)kCFBooleanTrue &&
        !property(card,CFSTR("OrchardStationStopped")) && !property(card,CFSTR("OrchardNoticeError")) &&
        !property(card,CFSTR("OrchardPeerPolicyHistory")) &&
        number(card,CFSTR("IOLinkStatus"),3) && number(card,CFSTR("OrchardStationRoleResult"),1) &&
        number(card,CFSTR("OrchardPeerFirmwareBit15"),2) && number(card,CFSTR("OrchardPeerCreateHistory"),0);
}

static int run(io_service_t card,io_service_t pump,bool request) {
    printf("Marvell controller: %s; unique peer worker: %s; exact policy driver: %s.\n",
           card ? "present":"absent",pump ? "present":"absent",observer() ? "yes":"no");
    if (!ready(card,pump)) {
        puts("No qualified observation. No command sent.");
        return 77;
    }
    if (!request) {
        puts("Preflight matched. No request. Confirm the current channel with ./orchard wifi-link.");
        return 0;
    }
    if (getuid() || geteuid() || !isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO)) return 77;
    char answer[16]={0};
    puts("Only on Sync, with a non-peer channel, work saved, screen visible and camera lights off.");
    puts("Type READ for one policy GET. No channel changes.");
    if (!fgets(answer,sizeof(answer),stdin) || strcmp(answer,"READ\n") || !ready(card,pump)) return 77;
    kern_return_t result=IORegistryEntrySetCFProperty(pump,CFSTR("ReadDualChannelPolicyOnce"),kCFBooleanTrue);
    if (result!=KERN_SUCCESS) {
        puts("Request not accepted. Do not retry.");
        return 77;
    }
    for (unsigned i=0;i<50;++i) {
        usleep(100000);
        if (!property(card,CFSTR("OrchardPeerPolicyHistory"))) continue;
        const bool on=number(card,CFSTR("OrchardPeerPolicyHistory"),6);
        if (!on && !number(card,CFSTR("OrchardPeerPolicyHistory"),5)) break;
        printf("Firmware reported policy %s. Not an AirDrop or timing result.\n",on ? "on":"off");
        return 0;
    }
    puts("No confirmed result. Do not retry. Check ./orchard airdrop.");
    return 77;
}

int main(int argc,const char **argv) {
    @autoreleasepool {
        if (argc>2 || (argc==2 && strcmp(argv[1],"--read-once"))) return 2;
        io_service_t card=uniqueService("MarvellW8897Controller"), pump=worker(card);
        int status=run(card,pump,argc==2);
        if (pump) IOObjectRelease(pump);
        if (card) IOObjectRelease(card);
        return status;
    }
}
