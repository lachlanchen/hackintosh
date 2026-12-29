// SPDX-License-Identifier: GPL-2.0-only
#ifdef ORCHARD_PEER_DURABLE
#include <fcntl.h>
#include <errno.h>
#include <assert.h>
static unsigned flushes,refuse;
static int inspect(int fd,int op) {
    assert(op==F_FULLFSYNC || op==F_GETFL);
    if (op==F_FULLFSYNC && ++flushes==refuse) { errno=EIO; return -1; }
    return fcntl(fd,op);
}
#define fcntl inspect
#endif
#include "../radio/peer/PeerRequestRecord.h"
#include <assert.h>
#ifdef ORCHARD_PEER_DURABLE
#undef fcntl
#endif

int main(void) {
    const uid_t uid=getuid();
    assert(uid && uid==geteuid());
    int fd=open("progress",O_WRONLY|O_CREAT|O_EXCL,0600);
    assert(fd>=0 && fchmod(fd,0600)==0 && peerProgressFile(fd,uid,0));
    assert(!peerProgressFile(fd,0,0) && !peerProgressFile(fd,uid+1,0));
    assert(!peerProgressFile(-1,uid,0) && !peerProgressFile(fd,uid,-1));
    off_t n=0;
    assert(!peerProgress(fd,uid,&n,"unknown\n") && !peerProgress(fd,uid,&n,"prompt\npaired\n"));
    assert(!peerProgress(fd,uid,NULL,"prompt\n") && !peerProgress(fd,uid,&n,NULL));
    assert(peerProgress(fd,uid,&n,"prompt\n") && n==7);
    assert(!peerProgressFile(fd,uid,0));
    assert(fchmod(fd,0640)==0 && !peerProgress(fd,uid,&n,"confirmed\n"));
    assert(fchmod(fd,0600)==0 && link("progress","alias")==0);
    assert(!peerProgressFile(fd,uid,n) && unlink("alias")==0);
    assert(lseek(fd,0,SEEK_SET)==0 && !peerProgressFile(fd,uid,n));
    assert(lseek(fd,0,SEEK_END)==n && peerProgress(fd,uid,&n,"confirmed\n"));
#ifdef ORCHARD_PEER_DURABLE
    assert(flushes==1 && peerProgress(fd,uid,&n,"submitting\n") && flushes==2);
    assert(peerProgress(fd,uid,&n,"accepted\n") && flushes==3);
#endif
#ifdef ORCHARD_PEER_RELAY
    assert(peerProgress(fd,uid,&n,"registered\n") && peerProgress(fd,uid,&n,"addressed\n"));
    assert(peerProgress(fd,uid,&n,"bound\n"));
#else
    assert(!peerProgress(fd,uid,&n,"registered\n") && !peerProgress(fd,uid,&n,"bound\n"));
#endif
    int modes[]={O_RDONLY,O_RDWR,O_WRONLY|O_APPEND};
    for (unsigned i=0;i<sizeof(modes)/sizeof(modes[0]);++i) {
        int other=open("progress",modes[i]);
        assert(other>=0 && lseek(other,0,SEEK_END)==n && !peerProgressFile(other,uid,n));
        assert(close(other)==0);
    }
    assert(write(fd,"s",1)==1 && !peerProgress(fd,uid,&n,"submitting\n"));
    assert(ftruncate(fd,255)==0 && lseek(fd,0,SEEK_END)==255);
    n=255;
    assert(!peerProgress(fd,uid,&n,"paired\n") && n==255);
    assert(unlink("progress")==0 && !peerProgressFile(fd,uid,n) && close(fd)==0);
#ifdef ORCHARD_PEER_DURABLE
    const char *const steps[]={"confirmed\n","submitting\n","accepted\n"};
    for (unsigned fault=1;fault<=3;++fault) {
        fd=open("progress",O_WRONLY|O_CREAT|O_EXCL,0600);
        assert(fd>=0 && fchmod(fd,0600)==0);
        n=0; flushes=0; refuse=fault;
        assert(peerProgress(fd,uid,&n,"prompt\n") && !flushes);
        for (unsigned j=0;j<fault-1;++j) assert(peerProgress(fd,uid,&n,steps[j]));
        const off_t before=n;
        assert(!peerProgress(fd,uid,&n,steps[fault-1]) && n==before && flushes==fault);
        // An ambiguous last write must not be mistaken for retry permission.
        assert(!peerProgress(fd,uid,&n,steps[fault-1]) && flushes==fault);
        assert(unlink("progress")==0 && close(fd)==0);
    }
#endif
    return 0;
}
