// SPDX-License-Identifier: MIT
// Run only through the attended USB trial. No file name, address, image
// length or hardware command can be specified by the caller.
#include "RequestEnvironment.h"
#include <sys/stat.h>
#include <fcntl.h>
#include <errno.h>

static const size_t bytes=0x90000;

static bool outputReady(void) {
    struct stat st;
    int fd=STDOUT_FILENO, flags=fcntl(fd,F_GETFL);
    return flags>=0 && (flags&O_ACCMODE)==O_WRONLY && !(flags&O_APPEND) &&
        !fstat(fd,&st) && S_ISREG(st.st_mode) && st.st_uid!=0 && st.st_nlink==1 &&
        (st.st_mode&07777)==0600 && !st.st_size && lseek(fd,0,SEEK_CUR)==0;
}

static bool present(io_service_t service,QualificationReport stage) {
    return service && [property(service,CFSTR("OrchardLayoutPolicy")) isEqual:@"capture-v10"] &&
        [property(service,CFSTR("OrchardBoardBudget")) isEqual:@"two-passes-v1"] &&
        snapshot(service)==stage && recordedTable() && allowedBoot() && fallbackReady() &&
        snapshot(service)==stage;
}

static bool advance(io_service_t s,QualificationReport stage,CFStringRef key,QualificationReport next) {
    return geteuid()==0 && isatty(STDIN_FILENO) && outputReady() && present(s,stage) &&
        IORegistryEntrySetCFProperty(s,key,kCFBooleanTrue)==KERN_SUCCESS && present(s,next);
}

static bool collect(io_service_t s) {
    if (!advance(s,WaitingForIdentity,CFSTR("IdentifyGP106"),WaitingForMemory)) return false;
    fprintf(stderr,"GTX 1060 identity verified and released.\n");
    if (!advance(s,WaitingForMemory,CFSTR("QualifyTrainingMemory"),WaitingForSize)) return false;
    fprintf(stderr,"Host pages released.\n");
    if (!advance(s,WaitingForSize,CFSTR("InspectGP106Inventory"),InitNeeded)) return false;
    fprintf(stderr,"Cold marker confirmed. Reading the fixed window twice.\n");
    if (!advance(s,InitNeeded,CFSTR("CaptureSurfaceGP106ROM"),BoardCopied)) return false;
    NSData *image=property(s,CFSTR("OrchardGP106BoardCopy"));
    NSData *fingerprint=property(s,CFSTR("OrchardBoardFingerprint"));
    uint8_t digest[CC_SHA256_DIGEST_LENGTH];
    if (![image isKindOfClass:NSData.class] || image.length!=bytes ||
        memcmp(image.bytes,"\x55\xaa",2) || ![fingerprint isKindOfClass:NSData.class] ||
        fingerprint.length!=sizeof(digest) || !CC_SHA256(image.bytes,(CC_LONG)bytes,digest) ||
        memcmp(fingerprint.bytes,digest,sizeof(digest)) || !present(s,BoardCopied) || !outputReady())
        return false;
    size_t sent=0;
    while (sent<bytes) {
        ssize_t n=write(STDOUT_FILENO,(const uint8_t *)image.bytes+sent,bytes-sent);
        if (n<0 && errno==EINTR) continue;
        if (n<=0) return false;
        sent+=(size_t)n;
    }
    return !fsync(STDOUT_FILENO) && present(s,BoardCopied);
}

int main(int argc,const char **argv) {
    @autoreleasepool {
        const bool request=argc==2 && !strcmp(argv[1],"--capture");
        if (!request && argc!=1) return 2;
        io_service_t service=uniqueService("OrchardGP106Qualification");
        bool ok=present(service,WaitingForIdentity);
        if (request && ok) ok=collect(service);
        if (service) IOObjectRelease(service);
        fprintf(stderr,"%s\n",request ?
            (ok ? "PCI released. Board data only, no GPU execution." : "Capture stopped. Do not retry.") :
            (ok ? "Board reader ready. No request." : "No eligible board reader. No request."));
        return ok ? 0 : 77;
    }
}
