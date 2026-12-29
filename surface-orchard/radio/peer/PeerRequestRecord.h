// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

// The caller creates this file as the desktop user. No root path lookup,
// variable text, USB writes, device identifiers or packet contents.
static inline bool peerProgressFile(int fd,uid_t uid,off_t size) {
    struct stat st;
    const int flags=fcntl(fd,F_GETFL);
    return uid && size>=0 && size<=256 && flags>=0 && (flags&O_ACCMODE)==O_WRONLY &&
        !(flags&O_APPEND) && !fstat(fd,&st) && S_ISREG(st.st_mode) && st.st_uid==uid &&
        st.st_nlink==1 && (st.st_mode&07777)==0600 && st.st_size==size &&
        lseek(fd,0,SEEK_CUR)==size;
}

static inline bool peerProgress(int fd,uid_t uid,off_t *cursor,const char *event) {
    if (!cursor || !event || !peerProgressFile(fd,uid,*cursor)) return false;
    static const char *const steps[]={"prompt\n","confirmed\n","submitting\n","declined\n","accepted\n",
#ifdef ORCHARD_PEER_RELAY
                                      "registered\n","addressed\n","bound\n",
#endif
                                      "prepared\n","attached\n","published\n","paired\n","unconfirmed\n"};
    size_t n=0;
    for (size_t i=0;i<sizeof(steps)/sizeof(steps[0]);++i) {
        if (!strcmp(event,steps[i])) { n=strlen(steps[i]); break; }
    }
    if (!n || *cursor+(off_t)n>256) return false;
    ssize_t done;
    do { done=write(fd,event,n); } while (done==-1 && errno==EINTR);
    if (done!=(ssize_t)n || fsync(fd)) return false;
#ifdef ORCHARD_PEER_DURABLE
    // These boundaries bracket registry access, not the driver's work loop.
    // Do not submit after a failed flush or retry an ambiguous submission.
    if ((!strcmp(event,"confirmed\n") || !strcmp(event,"submitting\n") ||
         !strcmp(event,"accepted\n")) && fcntl(fd,F_FULLFSYNC)<0) return false;
#endif
    *cursor+=done;
    return peerProgressFile(fd,uid,*cursor);
}
