// SPDX-License-Identifier: GPL-2.0-only
// Compile the actual trial host, replacing only external services with a
// deterministic scheduler. No radio, IOKit or kernel execution.
#include <IOKit/IOLocks.h>
#include <IOKit/IOLib.h>
#include <kern/thread_call.h>
#include <kern/clock.h>
#include <mach/mach_time.h>
#include <libkern/libkern.h>

extern "C" int puts(const char *);
extern "C" void exit(int) __attribute__((noreturn));
extern "C" void *calloc(size_t,size_t);
extern "C" void free(void *);
#define expect(test) do { if (!(test)) { puts("Failed: " #test); exit(1); } } while (0)

struct alignas(16) Job {
    bool pending,executing,once;
    unsigned waits;
    thread_call_func_t fn;
    void *param;
};
struct alignas(16) Lock { bool held; };
static Job jobs[32];
static unsigned allocated,freed,unsafe,afterFree,atRelease,trigger,late;
static bool posted,finished;
static Lock locks[32];
static unsigned depth,nlocks;
static void *root;
static void *newLock() {
    expect(nlocks<32);
    return &locks[nlocks++];
}
static void hold(void *opaque,bool on) {
    auto lock=static_cast<Lock *>(opaque);
    expect(lock && lock->held!=on);
    lock->held=on;
    if (on) ++depth;
    else { expect(depth); --depth; }
}
static Job *job(thread_call_t c) { return reinterpret_cast<Job *>(c); }
static thread_call_t alloc(thread_call_func_t fn,void *v,bool once) {
    expect(allocated<32);
    auto j=&jobs[allocated++];
    j->fn=fn; j->param=v; j->once=once;
    return reinterpret_cast<thread_call_t>(j);
}
static bool submit(thread_call_t c,uint64_t=0) {
    auto j=job(c);
    if (!j || !j->param) { ++afterFree; return false; }
    bool old=j->pending;
    j->pending=true;
    return old;
}
static bool cancelJob(thread_call_t c) {
    auto j=job(c); expect(j && j->param);
    bool old=j->pending;
    j->pending=false;
    return old;
}
static bool waitJob(thread_call_t c) {
    expect(!depth);
    auto j=job(c);
    const bool canceled=cancelJob(c);
    ++j->waits;
    // xnu-11417.140.69 thread_call_cancel_wait skips the wait if a
    // non-ONCE call has both an active and a pending invocation.
    if (!canceled || j->once) {
        if (!posted && j==&jobs[trigger] && j->executing && late<8) {
            posted=true;
            submit(reinterpret_cast<thread_call_t>(&jobs[late]));
        }
        j->executing=false;
    }
    return canceled;
}
static bool freeJob(thread_call_t c) {
    auto j=job(c);
    expect(!depth && j && j->param);
    if (j->pending || j->executing) { ++unsafe; return false; }
    j->param=nullptr;
    ++freed;
    return true;
}
static void dealloc(void *addr) {
    if (addr==root) finished=true;
    else free(addr);
}
static uint64_t now;
#ifndef ORCHARD_PRE_DRAIN
static unsigned sleeps,wakeups;
static bool injected;
static void surrender(IOLock *lock,unsigned *count) {
    expect(depth==1 && *count==1 && injected);
    hold(lock,false);
    *count=0;
    injected=false;
    ++sleeps;
    hold(lock,true);
}
#undef IOLockSleep
#undef IOLockWakeup
#define IOLockSleep(l,n,flags) surrender(l,n)
#define IOLockWakeup(l,n,all) do { expect(depth==1 && !*(n)); ++wakeups; } while (0)
#endif
#undef IOLockLock
#undef IOLockUnlock
#undef IOSimpleLockLock
#undef IOSimpleLockUnlock
#define IOLockLock(l) hold(l,true)
#define IOLockUnlock(l) hold(l,false)
#define IOLockAlloc() reinterpret_cast<IOLock *>(newLock())
#define IOLockFree(l) ((void)0)
#define IOSimpleLockLock(l) hold(l,true)
#define IOSimpleLockUnlock(l) hold(l,false)
#define IOSimpleLockAlloc() reinterpret_cast<IOSimpleLock *>(newLock())
#define IOSimpleLockFree(l) expect(!reinterpret_cast<Lock *>(l)->held)
#define thread_call_enter(c) ::submit(c)
#define thread_call_enter_delayed(c,t) ::submit(c,t)
#define thread_call_cancel(c) cancelJob(c)
#define thread_call_cancel_wait(c) waitJob(c)
#define thread_call_free(c) freeJob(c)
#define thread_call_allocate(f,v) alloc(f,v,false)
#define thread_call_allocate_with_options(f,v,p,o) alloc(f,v,(o)==THREAD_CALL_OPTIONS_ONCE)
#define IOMalloc(n) calloc(1,n)
#define IOFree(p,n) do { (void)(n); dealloc(p); } while (0)
#define clock_interval_to_deadline(ms,scale,p) (*(p)=now+(ms))
#define mach_absolute_time() now
#define IOLog(...) ((void)0)
#include "MarvellW8897MlanHost.cpp"

namespace Host=MarvellW8897MlanHost;
static Host::Context host;
static bool split;
static void *ownedTimer;
extern "C" mlan_status mlan_ioctl(t_void *adapter,pmlan_ioctl_req req) {
    expect(adapter==root && req==&host.scanReadRequest && !depth);
    if (split) {
        Host::beginShutdown(&host);
        waitJob(host.mainCall);
    }
    return MLAN_STATUS_PENDING;
}
extern "C" mlan_status mlan_unregister(t_void *adapter) {
    expect(adapter==root && Host::isShuttingDown(&host) && !depth);
    for (unsigned i=0;i<allocated;++i)
        if (jobs[i].executing || jobs[i].pending) ++atRelease;
    if (ownedTimer) expect(Host::freeTimerCallback(root,ownedTimer)==MLAN_STATUS_SUCCESS);
    return MLAN_STATUS_SUCCESS;
}
static void reset(unsigned from=32,unsigned to=32) {
    expect(!depth);
    bzero(&host,sizeof(host));
    bzero(jobs,sizeof(jobs));
    allocated=freed=unsafe=afterFree=atRelease=nlocks=0;
    split=posted=finished=false;
    now=0;
    ownedTimer=nullptr;
    root=host.adapter=&host;
    host.scanLock=reinterpret_cast<IOLock *>(newLock());
#ifndef ORCHARD_PRE_DRAIN
    host.timerLock=IOLockAlloc();
#endif
    trigger=from; late=to;
    thread_call_t *fields[]={&host.mainCall,&host.rxCall,&host.txCall,&host.commandCall,
                            &host.networkCall,&host.scanReadCall,&host.connectCall,&host.connectTimeoutCall};
    for (auto field:fields) {
#ifdef ORCHARD_PRE_DRAIN
        *field=thread_call_allocate(nullptr,&host);
#else
        *field=Host::workerCall(nullptr,&host);
#endif
    }
}
#ifndef ORCHARD_PRE_DRAIN
static unsigned delivered;
static bool rearm,closeInside;
static void invoke(void *v) {
    expect(v==&host && !depth && host.timerCallbacks==1);
    ++delivered;
    if (rearm) {
        expect(Host::startTimerCallback(&host,ownedTimer,1,100)==MLAN_STATUS_SUCCESS);
        ++now;
    }
    if (closeInside) Host::beginShutdown(&host);
}
static Host::Timer *newTimer() {
    void *t=nullptr;
    expect(Host::initTimerCallback(&host,&t,invoke,&host)==MLAN_STATUS_SUCCESS);
    expect(t && host.timers==t && job(host.timers->call)->once);
    return host.timers;
}
static void checkTimers() {
    reset();
    auto timer=newTimer();
    ownedTimer=timer;
    auto j=job(timer->call);
    expect(Host::startTimerCallback(nullptr,timer,0,4)==MLAN_STATUS_FAILURE);
    expect(Host::startTimerCallback(&host,timer,0,0)==MLAN_STATUS_FAILURE);
    expect(Host::startTimerCallback(&host,timer,0,4)==MLAN_STATUS_SUCCESS);
    now=2;
    expect(Host::startTimerCallback(&host,timer,0,5)==MLAN_STATUS_SUCCESS);
    now=4;
    Host::timerFired(timer,nullptr);
    expect(j->pending && timer->active && !delivered && !host.timerCallbacks);
    now=7;
    j->pending=false;
    Host::timerFired(timer,nullptr);
    expect(delivered==1 && !j->pending && !timer->active);
    expect(Host::startTimerCallback(&host,timer,1,9)==MLAN_STATUS_SUCCESS);
    now=16;
    rearm=true;
    j->pending=false;
    Host::timerFired(timer,nullptr);
    expect(delivered==2 && timer->deadline==116 && j->pending);
    rearm=false;
    now=116;
    j->pending=false;
    Host::timerFired(timer,nullptr);
    expect(delivered==3 && timer->deadline==216 && j->pending);
    closeInside=true;
    now=216;
    j->pending=false;
    Host::timerFired(timer,nullptr);
    expect(delivered==4 && !j->pending && !host.timerCallbacks && wakeups==1);
    closeInside=false;
    expect(Host::startTimerCallback(&host,timer,1,10)==MLAN_STATUS_FAILURE);
    Host::timerFired(timer,nullptr);
    void *lateTimer=timer;
    expect(delivered==4 && Host::initTimerCallback(&host,&lateTimer,invoke,&host)==MLAN_STATUS_FAILURE);
    expect(!lateTimer);
    Host::unregisterCore(&host);
    expect(finished && freed==9 && !unsafe && !atRelease && !afterFree && !host.timers);

    for (unsigned count=1;count<=16;++count) {
        reset();
        for (unsigned i=0;i<count;++i) {
            auto current=newTimer();
            if (i==count/2) ownedTimer=current;
            expect(Host::startTimerCallback(&host,current,i%2,i+1)==MLAN_STATUS_SUCCESS);
            job(current->call)->executing=true;
        }
        injected=true; host.timerCallbacks=1;
        Host::unregisterCore(&host);
        expect(finished && freed==8+count && !unsafe && !afterFree && !atRelease);
        expect(!host.timers && !depth && !injected && sleeps==count);
    }
    puts("Timers: stale deadline, self-rearm, admission, close and 136 mixed-ownership drains passed.");
}
#endif
int main() {
    // Pause the real scan worker inside mlan_ioctl. Close and cancel
    // mainCall there. A PENDING result schedules it behind cancellation.
    reset();
    host.scanPhase=2;
    split=true;
    Host::scanReadCallFired(&host,nullptr);
    expect(jobs[0].pending && jobs[0].waits==1 && Host::isShuttingDown(&host));
    unsigned overlap=0,requeued=0;
    for (unsigned i=0;i<8;++i) {
        reset();
        jobs[i].executing=jobs[i].pending=true;
        Host::unregisterCore(&host);
        expect(finished && !afterFree);
        overlap+=!!(unsafe || atRelease || freed!=8);
        for (unsigned j=0;j<8;++j) {
            reset(i,j);
            jobs[i].executing=true;
            Host::unregisterCore(&host);
            expect(finished && posted && !afterFree);
            requeued+=!!(unsafe || atRelease || freed!=8);
        }
    }
#ifdef ORCHARD_PRE_DRAIN
    expect(overlap==8 && requeued==36);
    puts("Reference: active+pending missed on 8 workers; 36/64 late pairings missed a drain.");
#else
    expect(!overlap && !requeued);
    puts("Drain: 8 active+pending workers and all 64 late pairings cleared before MLAN release.");
    checkTimers();
#endif
}
