// SPDX-License-Identifier: MIT
#ifdef KERNEL
#error "Host-only IOKit fixture"
#endif
#include <atomic>
#include <mutex>
#include <thread>

#ifdef ORCHARD_PMU_DECODE
struct IOLock {
    std::mutex mutex;
    std::thread::id holder{};
};
static void IOLockLock(IOLock *l) {
    l->mutex.lock();
    l->holder=std::this_thread::get_id();
}
static void IOLockUnlock(IOLock *l) {
    assert(l->holder==std::this_thread::get_id());
    l->holder={};
    l->mutex.unlock();
}
#endif

struct IOSimpleLock {
    std::mutex mutex;
    const std::thread::id worker=std::this_thread::get_id();
    unsigned interrupt=0;
    void (*callback)(void *)=nullptr;
    void *owner=nullptr;
};
static void IOSimpleLockLock(IOSimpleLock *l) {
    l->mutex.lock();
    if (l->worker!=std::this_thread::get_id()) return;
    assert(!rig->locked);
    rig->locked=true;
    if (++rig->locks==l->interrupt) {
        assert(l->callback && l->owner);
        l->callback(l->owner);
    }
}
static void IOSimpleLockUnlock(IOSimpleLock *l) {
    if (l->worker==std::this_thread::get_id()) {
        assert(rig->locked);
        rig->locked=false;
    }
    l->mutex.unlock();
}
static std::atomic<unsigned> pauseHandshake{0};
#ifdef ORCHARD_COLD_COPY
void IODelay(unsigned us) {
    // The combined worker outlives the programming mappings. Once the
    // fixture changes to the FIFO pages, advance the copy clock instead.
    if (!rig || !rig->bar.rom) {
        assert(us==5);
        ++delays;
        return;
    }
#else
static void IODelay(unsigned us) {
#endif
    assert(rig && !rig->locked);
    if (!rig->pause(us)) std::abort();
    if (pauseHandshake.load()==1) {
        pauseHandshake.store(2);
        while (pauseHandshake.load()==2) std::this_thread::yield();
    }
}
