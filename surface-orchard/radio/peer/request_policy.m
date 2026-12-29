// SPDX-License-Identifier: GPL-2.0-only
// No service open. No policy value, frequency or command body from userland.
#include "../../gpu/gp106/RequestDesktop.h"
#include "../../fusion/ServiceAbsence.h"
#ifdef ORCHARD_PEER_DIALOG
#if !defined(ORCHARD_PEER_RELAY) || !defined(ORCHARD_PEER_STEADY)
#error "On-screen approval is only available for the recorded Relay transaction"
#endif
#include "../../tools/DeviceConsent.h"
#endif
#ifdef ORCHARD_PEER_STEADY
#include "../../tools/ConsoleSession.h"
#include "PeerRequestRecord.h"
#ifndef ORCHARD_PEER_LATE
#error "Steady requires a pinned desktop helper"
#endif
#endif
#import <IOKit/kext/KextManager.h>
#ifdef ORCHARD_PEER_LATE
#include <time.h>
#if !defined(ORCHARD_DESKTOP_UUID) || defined(ORCHARD_STATION_SAMPLE)
#error "Build the one-shot desktop helper with its reviewed station UUID"
#endif
#endif

static NSString *const bundle=@"brainworks.driver.MarvellW8897";

static bool observer(void) {
    NSDictionary *drivers=CFBridgingRelease(KextManagerCopyLoadedKextInfo(
        (__bridge CFArrayRef)@[bundle],(__bridge CFArrayRef)@[@"OSBundleUUID"]));
    NSDictionary *radio=drivers[bundle];
    if (![radio isKindOfClass:NSDictionary.class]) return false;
    NSData *uuid=radio[@"OSBundleUUID"];
    if (![uuid isKindOfClass:NSData.class] || uuid.length!=16) return false;
    NSUUID *idNumber=[[NSUUID alloc] initWithUUIDBytes:uuid.bytes];
#ifdef ORCHARD_PEER_LATE
    return [idNumber.UUIDString isEqualToString:@ORCHARD_DESKTOP_UUID];
#elif defined(ORCHARD_STATION_SAMPLE)
    return [idNumber.UUIDString isEqualToString:@"0648BD42-5E21-32AA-9163-AEA7BF60B2A6"];
#else
    return [idNumber.UUIDString isEqualToString:@"405B7F38-073C-362A-ADEC-1C4A0C2BFF0D"];
#endif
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
#ifdef ORCHARD_STATION_SAMPLE
        !property(card,CFSTR("OrchardPeerStationTiming")) &&
        !property(card,CFSTR("OrchardPeerReceiptHistory")) &&
#endif
        number(card,CFSTR("IOLinkStatus"),3) && number(card,CFSTR("OrchardStationRoleResult"),1) &&
#ifdef ORCHARD_PEER_LATE
        number(card,CFSTR("OrchardPeerFirmwareBit15"),2) &&
#ifdef ORCHARD_PEER_WAKE
        !property(card,CFSTR("OrchardPeerHandoff")) &&
#endif
#ifdef ORCHARD_PEER_RELAY
        !property(card,CFSTR("OrchardPeerBindHistory")) &&
#endif
        !property(card,CFSTR("OrchardPeerCreateHistory")) &&
        !property(card,CFSTR("OrchardPeerStartHistory")) &&
        !property(card,CFSTR("OrchardPeerSetupHistory"));
#else
        number(card,CFSTR("OrchardPeerFirmwareBit15"),2) && number(card,CFSTR("OrchardPeerCreateHistory"),0);
#endif
}

#ifdef ORCHARD_PEER_STEADY
static bool attended(uid_t uid) {
    if (getuid() || geteuid() || !isatty(STDIN_FILENO) || !isatty(STDERR_FILENO) ||
        tcgetpgrp(STDIN_FILENO)!=getpgrp() || tcgetpgrp(STDERR_FILENO)!=getpgrp()) return false;
    CFDictionaryRef session=CGSessionCopyCurrentDictionary();
    bool present=orchardConsoleSession(session,uid);
    if (session) CFRelease(session);
    return present;
}

static int submitRecorded(io_service_t card,io_service_t pump,uid_t uid,off_t *cursor,uint64_t began) {
    if (!ready(card,pump) || !peerProgress(STDOUT_FILENO,uid,cursor,"submitting\n") ||
        !attended(uid) || clock_gettime_nsec_np(CLOCK_MONOTONIC)-began>=60000000000ULL) return 77;
    const kern_return_t result=IORegistryEntrySetCFProperty(pump,CFSTR("StartSurfacePeerOnce"),kCFBooleanTrue);
    if (result!=KERN_SUCCESS) {
        (void)peerProgress(STDOUT_FILENO,uid,cursor,"declined\n");
        return 77;
    }
    if (!peerProgress(STDOUT_FILENO,uid,cursor,"accepted\n")) return 77;
    fprintf(stderr,"Peer request accepted. This is not a transfer.\n");
    const char *const events[]={"prepared\n","attached\n","published\n","paired\n"};
#ifdef ORCHARD_PEER_RELAY
    const char *const transitions[]={"registered\n","addressed\n","bound\n"};
    unsigned observed=0;
#endif
    const uint64_t start=clock_gettime_nsec_np(CLOCK_MONOTONIC);
    unsigned last=0;
    for (unsigned i=0;i<120 && start;++i) {
        if (clock_gettime_nsec_np(CLOCK_MONOTONIC)-start>=8000000000ULL) break;
#ifdef ORCHARD_PEER_WAKE
        if (!property(card,CFSTR("OrchardPeerHandoff")) && !last) {
            usleep(i<36 ? 5000 : 100000);
            continue;
        }
        if (!number(card,CFSTR("OrchardPeerHandoff"),1)) break;
#endif
        id value=property(card,CFSTR("OrchardPeerStartHistory"));
        if (value) {
            if (![value isKindOfClass:NSNumber.class] ||
                CFGetTypeID((__bridge CFTypeRef)value)!=CFNumberGetTypeID() ||
                CFNumberIsFloatType((__bridge CFNumberRef)value)) break;
            const unsigned step=[value unsignedIntValue];
#ifdef ORCHARD_PEER_WAKE
            // Steps 1..7 are live startup, not errors or evidence of a
            // published port. They can now be visible on the first poll.
            if (![value isEqual:@(step)] || !step || step>11 || step<last) break;
            if (step<8) {
                last=step;
                usleep(i<36 ? 5000 : 100000);
                continue;
            }
#else
            if (![value isEqual:@(step)] || step<8 || step>11 || step<last) break;
#endif
            // Do not interpolate intermediate events missed between polls.
#ifdef ORCHARD_PEER_RELAY
            if (step>=10) {
                id bind=property(card,CFSTR("OrchardPeerBindHistory"));
                if (bind) {
                    if (![bind isKindOfClass:NSNumber.class] ||
                        CFGetTypeID((__bridge CFTypeRef)bind)!=CFNumberGetTypeID() ||
                        CFNumberIsFloatType((__bridge CFNumberRef)bind)) break;
                    const unsigned n=[bind unsignedIntValue];
                    if (![bind isEqual:@(n)] || n<1 || n>3 || n<observed) break;
                    if (step==10 && last<10 && !peerProgress(STDOUT_FILENO,uid,cursor,events[2])) return 77;
                    if (n>observed && !peerProgress(STDOUT_FILENO,uid,cursor,transitions[n-1])) return 77;
                    if (step==10) last=10;
                    observed=n;
                } else if (observed) break;
                if (step==11 && observed!=3) break;
            }
#endif
            if (step>last && !peerProgress(STDOUT_FILENO,uid,cursor,events[step-8])) return 77;
            if (step==11) return 0;
            last=step;
        }
        usleep(i<36 ? 5000 : 100000);
    }
    (void)peerProgress(STDOUT_FILENO,uid,cursor,"unconfirmed\n");
    return 77;
}

static int startRecorded(void) {
    struct stat st;
    off_t cursor=0;
    const uint64_t began=clock_gettime_nsec_np(CLOCK_MONOTONIC);
    if (!began || fstat(STDOUT_FILENO,&st) || !attended(st.st_uid) || !observer() ||
        !peerProgress(STDOUT_FILENO,st.st_uid,&cursor,"prompt\n")) return 77;
#ifdef ORCHARD_PEER_DIALOG
    if (!orchardLocalConfirm(STDERR_FILENO, CFSTR("Orchard: start the AirDrop interface once?"),
        CFSTR("This may freeze the Mac. Continue only at the Surface with work saved, screen visible, "
              "cameras closed, lights off, base, charger and separate network connected. "
              "No file will be sent. No automatic retry."), CFSTR("Start Once"))) return 77;
#else
    fprintf(stderr,"At the Surface: work saved, screen visible, AC, base and en1 connected, Camera closed, lights off.\n"
                   "May freeze the Mac. Type PEER for a single attempt. No automatic retry.\n");
    char answer[16]={0};
    if (!fgets(answer,sizeof(answer),stdin) || strcmp(answer,"PEER\n")) return 77;
#endif
    if (!attended(st.st_uid) ||
        clock_gettime_nsec_np(CLOCK_MONOTONIC)-began>=60000000000ULL ||
        !peerProgress(STDOUT_FILENO,st.st_uid,&cursor,"confirmed\n")) return 77;
    io_service_t card=uniqueService("MarvellW8897Controller"), pump=worker(card);
    int status=submitRecorded(card,pump,st.st_uid,&cursor,began);
    if (pump) IOObjectRelease(pump);
    if (card) IOObjectRelease(card);
    return status;
}
#endif

static int run(io_service_t card,io_service_t pump,bool request) {
#ifdef ORCHARD_PEER_LATE
    printf("Marvell controller: %s; unique peer worker: %s; exact desktop driver: %s.\n",
#else
    printf("Marvell controller: %s; unique peer worker: %s; exact policy driver: %s.\n",
#endif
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
#ifdef ORCHARD_PEER_LATE
    const uint64_t began=clock_gettime_nsec_np(CLOCK_MONOTONIC);
    puts("At the Surface only: work saved, screen visible, charger, base and backup link attached.");
    puts("Camera must be closed and both lights off. This may freeze the Mac.");
    puts("Type PEER to request one peer startup. No automatic retry or channel change.");
    if (!began || !fgets(answer,sizeof(answer),stdin) || strcmp(answer,"PEER\n") ||
        tcgetpgrp(STDIN_FILENO)!=getpgrp() || !ready(card,pump) ||
        clock_gettime_nsec_np(CLOCK_MONOTONIC)-began>=60000000000ULL) {
        puts("Cancelled or live state changed. No request sent.");
        return 77;
    }
    kern_return_t result=IORegistryEntrySetCFProperty(pump,CFSTR("StartSurfacePeerOnce"),kCFBooleanTrue);
#elif defined(ORCHARD_STATION_SAMPLE)
    puts("Only on the paired observer, on a non-peer channel, with work saved, screen visible and cameras off.");
    puts("Type SAMPLE for one policy GET and up to two station clock GETs. No channel changes.");
    if (!fgets(answer,sizeof(answer),stdin) || strcmp(answer,"SAMPLE\n") || !ready(card,pump)) return 77;
    kern_return_t result=IORegistryEntrySetCFProperty(pump,CFSTR("ReadPolicyAndStationTimeOnce"),kCFBooleanTrue);
#else
    puts("Only on Sync, with a non-peer channel, work saved, screen visible and camera lights off.");
    puts("Type READ for one policy GET. No channel changes.");
    if (!fgets(answer,sizeof(answer),stdin) || strcmp(answer,"READ\n") || !ready(card,pump)) return 77;
    kern_return_t result=IORegistryEntrySetCFProperty(pump,CFSTR("ReadDualChannelPolicyOnce"),kCFBooleanTrue);
#endif
    if (result!=KERN_SUCCESS) {
        puts("Request not accepted. Do not retry.");
        return 77;
    }
#ifdef ORCHARD_PEER_LATE
    puts("Request accepted. Checking peer startup, not AirDrop delivery.");
    for (unsigned i=0;i<80;++i) {
        usleep(100000);
        if (number(card,CFSTR("OrchardPeerStartHistory"),11)) {
#ifdef ORCHARD_PEER_WAKE
            if (!number(card,CFSTR("OrchardPeerHandoff"),1) ||
                !number(card,CFSTR("OrchardPeerBindHistory"),3)) break;
#endif
            puts("The driver observed a paired port. Check ./orchard airdrop for a current Apple claim.");
            return 0;
        }
    }
#else
    for (unsigned i=0;i<50;++i) {
        usleep(100000);
        if (!property(card,CFSTR("OrchardPeerPolicyHistory"))) continue;
        const bool on=number(card,CFSTR("OrchardPeerPolicyHistory"),6);
        if (!on && !number(card,CFSTR("OrchardPeerPolicyHistory"),5)) break;
#ifdef ORCHARD_STATION_SAMPLE
        if (!property(card,CFSTR("OrchardPeerStationTiming"))) continue;
        printf("Firmware reported policy %s. For the timing result run ./orchard airdrop.\n",on ? "on":"off");
#else
        printf("Firmware reported policy %s. Not an AirDrop or timing result.\n",on ? "on":"off");
#endif
        return 0;
    }
#endif
    puts("No confirmed result. Do not retry. Check ./orchard airdrop.");
    return 77;
}

int main(int argc,const char **argv) {
    @autoreleasepool {
#ifdef ORCHARD_PEER_DIALOG
        if (argc==2 && !strcmp(argv[1],"--check-console")) return orchardLocalUser() ? 0 : 77;
#endif
#ifdef ORCHARD_PEER_STEADY
        if (argc==2 && !strcmp(argv[1],"--start-recorded")) return startRecorded();
        if (argc!=1) return 2;
#elif defined(ORCHARD_PEER_LATE)
        if (argc>2 || (argc==2 && strcmp(argv[1],"--start-once"))) return 2;
#elif defined(ORCHARD_STATION_SAMPLE)
        if (argc>2 || (argc==2 && strcmp(argv[1],"--sample-once"))) return 2;
#else
        if (argc>2 || (argc==2 && strcmp(argv[1],"--read-once"))) return 2;
#endif
        io_service_t card=uniqueService("MarvellW8897Controller"), pump=worker(card);
        int status=run(card,pump,argc==2);
        if (pump) IOObjectRelease(pump);
        if (card) IOObjectRelease(card);
        return status;
    }
}
