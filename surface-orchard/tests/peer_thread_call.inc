// SPDX-License-Identifier: GPL-2.0-only
#include <mutex>
#include <thread>
#include <atomic>
using IOOptionBits=unsigned;
using thread_call_param_t=void *;
using IOLock=std::mutex;
using IOService=struct TestService;
#define OSDeclareDefaultStructors(t)
#define OSDefineMetaClassAndStructors(t,b)
static unsigned pumpFault,pumpLocks;
static IOLock *IOLockAlloc() {
    if (pumpFault==2) return nullptr;
    ++pumpLocks;
    return new std::mutex;
}
static void IOLockLock(IOLock *p) { p->lock(); }
static void IOLockUnlock(IOLock *p) { p->unlock(); }
static void IOLockFree(IOLock *p) { assert(pumpLocks); --pumpLocks; delete p; }
enum { THREAD_CALL_PRIORITY_KERNEL=1, THREAD_CALL_OPTIONS_ONCE=2, kMillisecondScale=1000000 };
struct TestCall {
    void (*fn)(void *,void *);
    void *param;
    bool pending;
    uint64_t due;
    unsigned turns;
};
using thread_call_t=TestCall *;
static TestCall *scheduled;
static thread_call_t thread_call_allocate_with_options(void (*f)(void *,void *),void *p,
                                                       unsigned priority,unsigned opts) {
    assert(priority==THREAD_CALL_PRIORITY_KERNEL && opts==THREAD_CALL_OPTIONS_ONCE && !scheduled);
    if (pumpFault==3) return nullptr;
    return scheduled=new TestCall{f,p,false,0,0};
}
static bool thread_call_free(thread_call_t job) {
    assert(job==scheduled && !job->pending);
    delete job;
    scheduled=nullptr;
    return true;
}
static void clock_interval_to_deadline(unsigned ms,unsigned scale,uint64_t *due) {
    assert(scale==kMillisecondScale && ms && ms<=250);
    *due=now+ms*uint64_t(scale);
}
static void thread_call_enter_delayed(thread_call_t job,uint64_t due) {
    assert(job==scheduled && !job->pending && due>=now);
    job->pending=true;
    job->due=due;
}
#ifdef ORCHARD_PEER_WAKE
static TestCall stationJob;
#endif
static void thread_call_enter(thread_call_t job) {
#ifdef ORCHARD_PEER_WAKE
    if (job==&stationJob) {
        ++job->turns;
        job->pending=true;
        return;
    }
#endif
    thread_call_enter_delayed(job,now);
}
static bool thread_call_cancel(thread_call_t job) {
    assert(job==scheduled);
    const bool queued=job->pending;
    job->pending=false;
    return queued;
}
static void fire() {
    assert(scheduled && scheduled->pending);
    if (now<scheduled->due) now=scheduled->due;
    scheduled->pending=false;
    ++scheduled->turns;
    scheduled->fn(scheduled->param,nullptr);
}
