// SPDX-License-Identifier: MIT
// Run only through the attended USB trial. No file name, address, image
// length or hardware command can be specified by the caller.
#include "RequestEnvironment.h"
#include "CaptureVideo.h"
#include "../../fusion/ServiceAbsence.h"
#include "../../tools/ConsoleSession.h"
#include <sys/stat.h>
#include <fcntl.h>
#include <errno.h>

#ifdef ORCHARD_PMU_STATUS
static bool outputReady(uid_t owner) {
    struct stat st;
    return owner && !stat("/dev/console",&st) && owner==st.st_uid &&
        isatty(STDOUT_FILENO) && tcgetpgrp(STDOUT_FILENO)==getpgrp();
}
#else
static const size_t bytes=0x90000;

static bool outputReady(uid_t owner) {
    struct stat st;
    int fd=STDOUT_FILENO, flags=fcntl(fd,F_GETFL);
    return flags>=0 && (flags&O_ACCMODE)==O_WRONLY && !(flags&O_APPEND) &&
        !fstat(fd,&st) && S_ISREG(st.st_mode) && owner && st.st_uid==owner && st.st_nlink==1 &&
        (st.st_mode&07777)==0600 && !st.st_size && lseek(fd,0,SEEK_CUR)==0;
}

#endif
typedef struct { uid_t owner; uint64_t video; } CaptureSession;

static bool attended(CaptureSession session) {
    if (getuid() || geteuid() || !isatty(STDIN_FILENO) || !isatty(STDERR_FILENO) ||
        tcgetpgrp(STDIN_FILENO)!=getpgrp() || tcgetpgrp(STDERR_FILENO)!=getpgrp()) return false;
    CFDictionaryRef desktop=CGSessionCopyCurrentDictionary();
    bool ok=orchardConsoleSession(desktop,session.owner);
    if (desktop) CFRelease(desktop);
    if (!ok) return false;
    io_service_t video=uniqueService("OrchardFrontVideo");
    if (!video) return false;
    uint64_t observed=0;
    CFMutableDictionaryRef properties=NULL;
    ok=IORegistryEntryGetRegistryEntryID(video,&observed)==KERN_SUCCESS &&
       IORegistryEntryCreateCFProperties(video,&properties,NULL,0)==KERN_SUCCESS &&
       captureVideoQuiet((__bridge NSDictionary *)properties,session.video,observed) &&
       serviceAbsent("OrchardCamera") && serviceAbsent("OrchardCameraUserClient") &&
       serviceAbsent("OrchardFrontVideoClient");
    if (properties) CFRelease(properties);
    IOObjectRelease(video);
    return ok;
}

static bool present(io_service_t service,QualificationReport stage) {
#ifdef ORCHARD_PMU_STATUS
    return service &&
#else
    return service && [property(service,CFSTR("OrchardLayoutPolicy")) isEqual:@"capture-v10"] &&
        [property(service,CFSTR("OrchardBoardBudget")) isEqual:@"two-passes-v1"] &&
#endif
        snapshot(service)==stage && recordedTable() && allowedBoot() && fallbackReady() &&
        snapshot(service)==stage;
}

static bool advance(CaptureSession session,io_service_t s,QualificationReport stage,
                    CFStringRef key,QualificationReport next) {
    return outputReady(session.owner) && present(s,stage) && attended(session) &&
        IORegistryEntrySetCFProperty(s,key,kCFBooleanTrue)==KERN_SUCCESS &&
        present(s,next) && attended(session);
}

#ifdef ORCHARD_PMU_STATUS
static bool powerResult(io_service_t s) {
    if (!s || snapshot(s)!=PowerObserved) return false;
    id value=property(s,CFSTR("OrchardPmuStatus"));
    if (![value isKindOfClass:NSNumber.class]) return false;
    unsigned word=[value unsignedIntValue], reason=orchard_power_reason(word);
    static const char *const names[]={"","reset","IMEM scrub","DMEM scrub","both memories scrubbing",
        "core busy","external busy","core and external busy","unknown idle bits","halt interrupt flag",
        "alias flag","other control flags","quiet capacity sample",
#ifdef ORCHARD_PMU_LIMITS
        "halt flag, no IRQ pending","halt flag and halt IRQ pending","halt flag with other IRQs"
#endif
    };
    if (!reason || reason>=sizeof(names)/sizeof(*names) || !exactNumber(value,word) ||
        snapshot(s)!=PowerObserved) return false;
#ifdef ORCHARD_PMU_SETTLE
    id history=property(s,CFSTR("OrchardPmuTrace"));
    if (![history isKindOfClass:NSNumber.class]) return false;
    const unsigned trace=[history unsignedIntValue], samples=orchard_power_samples(word,trace);
    if (!samples || !exactNumber(history,trace) || snapshot(s)!=PowerObserved) return false;
    if (samples>1) {
        fprintf(stderr,"GP106 scrub: %s",names[trace&15]);
        if (samples==3) fprintf(stderr," -> %s",names[(trace>>4)&15]);
        fprintf(stderr," -> %s (%u pairs; final check after %u us).\n",
                names[reason],samples,(trace>>8)&0x3ffff);
    }
#endif
    fprintf(stderr,"GP106 power controller: %s.\n",names[reason]);
#ifdef ORCHARD_PMU_LINES
    if (trace&OrchardLinesChecked)
        fprintf(stderr,"Local IRQ mask %s; external error valid bit %s. CPUCTL is nonzero. No execution.\n",
                trace&OrchardLocalMask ? "nonzero" : "zero",trace&OrchardExternalError ? "set" : "clear");
    else fprintf(stderr,"Local IRQ mask and external error state not sampled.\n");
#endif
#ifdef ORCHARD_PMU_LIMITS
    if (orchard_power_capacity(reason)) {
        const unsigned code=word&511, data=(word>>9)&511;
        fprintf(stderr,"IMEM %u, DMEM %u (256-byte blocks). %s the 63/89 Surface estimate. "
                "Not a firmware or execution grant.\n",code,data,
                code>=63 && data>=89 ? "Meets" : "Below");
    }
#else
    if (reason==OrchardQuiet) fprintf(stderr,"IMEM %u, DMEM %u (256-byte blocks).\n",
                                      word&511,(word>>9)&511);
#endif
    return true;
}
#endif

static bool collect(io_service_t s) {
    struct stat st;
#ifdef ORCHARD_PMU_STATUS
    if (stat("/dev/console",&st) || !outputReady(st.st_uid)) return false;
#else
    if (fstat(STDOUT_FILENO,&st) || !outputReady(st.st_uid)) return false;
#endif
    CaptureSession session={st.st_uid,0};
    io_service_t video=uniqueService("OrchardFrontVideo");
    if (!video) return false;
    kern_return_t result=IORegistryEntryGetRegistryEntryID(video,&session.video);
    IOObjectRelease(video);
    if (result!=KERN_SUCCESS || !session.video) return false;
    if (!advance(session,s,WaitingForIdentity,CFSTR("IdentifyGP106"),WaitingForMemory)) return false;
    fprintf(stderr,"GTX 1060 identity verified and released.\n");
    if (!advance(session,s,WaitingForMemory,CFSTR("QualifyTrainingMemory"),WaitingForSize)) return false;
    fprintf(stderr,"Host pages released.\n");
    if (!advance(session,s,WaitingForSize,CFSTR("InspectGP106Inventory"),InitNeeded)) return false;
#ifdef ORCHARD_PMU_STATUS
    fprintf(stderr,"Cold marker confirmed. Checking power-controller status once.\n");
    if (!advance(session,s,InitNeeded,CFSTR("ObserveGP106Power"),PowerObserved)) return false;
    return powerResult(s) && present(s,PowerObserved) && outputReady(session.owner) && attended(session);
#else
    fprintf(stderr,"Cold marker confirmed. Reading the fixed window twice.\n");
    if (!advance(session,s,InitNeeded,CFSTR("CaptureSurfaceGP106ROM"),BoardCopied)) return false;
    NSData *image=property(s,CFSTR("OrchardGP106BoardCopy"));
    NSData *fingerprint=property(s,CFSTR("OrchardBoardFingerprint"));
    uint8_t digest[CC_SHA256_DIGEST_LENGTH];
    if (![image isKindOfClass:NSData.class] || image.length!=bytes ||
        memcmp(image.bytes,"\x55\xaa",2) || ![fingerprint isKindOfClass:NSData.class] ||
        fingerprint.length!=sizeof(digest) || !CC_SHA256(image.bytes,(CC_LONG)bytes,digest) ||
        memcmp(fingerprint.bytes,digest,sizeof(digest)) || !present(s,BoardCopied) ||
        !outputReady(session.owner) || !attended(session))
        return false;
    size_t sent=0;
    while (sent<bytes) {
        ssize_t n=write(STDOUT_FILENO,(const uint8_t *)image.bytes+sent,bytes-sent);
        if (n<0 && errno==EINTR) continue;
        if (n<=0) return false;
        sent+=(size_t)n;
    }
    return !fsync(STDOUT_FILENO) && present(s,BoardCopied) && attended(session);
#endif
}

int main(int argc,const char **argv) {
    @autoreleasepool {
#ifdef ORCHARD_PMU_STATUS
        const bool request=argc==2 && !strcmp(argv[1],"--observe-power");
        if (argc==2 && !strcmp(argv[1],"--result")) {
            io_service_t service=uniqueService("OrchardGP106Qualification");
            bool ok=powerResult(service);
            if (service) IOObjectRelease(service);
            fprintf(stderr,"%s\n",ok ? "Cached status only. No new GPU request." :
                    "No released power result in this boot. No GPU request.");
            return ok ? 0 : 77;
        }
#else
        const bool request=argc==2 && !strcmp(argv[1],"--capture");
#endif
        if (!request && argc!=1) return 2;
        io_service_t service=uniqueService("OrchardGP106Qualification");
        bool ok=present(service,WaitingForIdentity);
        if (request && ok) ok=collect(service);
        if (service) IOObjectRelease(service);
#ifdef ORCHARD_PMU_STATUS
        fprintf(stderr,"%s\n",request ?
            (ok ? "PCI released. No firmware read or GPU execution." : "Status stopped. Do not retry.") :
            (ok ? "Power observer ready. No request." : "No eligible power observer. No request."));
#else
        fprintf(stderr,"%s\n",request ?
            (ok ? "PCI released. Board data only, no GPU execution." : "Capture stopped. Do not retry.") :
            (ok ? "Board reader ready. No request." : "No eligible board reader. No request."));
#endif
        return ok ? 0 : 77;
    }
}
