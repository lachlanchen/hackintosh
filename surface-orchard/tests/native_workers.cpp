// SPDX-License-Identifier: GPL-2.0-only
#include <cassert>
#include <cstdio>

struct IOWorkLoop {
    static IOWorkLoop *source;
    unsigned references=0;
    bool threaded=true;
    static IOWorkLoop *workLoop() {
        if (source) ++source->references;
        return source;
    }
    virtual const void *getThread() const { return threaded ? this : nullptr; }
    void release() { assert(references); --references; }
};
struct IO80211WorkQueue : IOWorkLoop {
    static IO80211WorkQueue *source;
    static IO80211WorkQueue *workQueue() {
        if (source) ++source->references;
        return source;
    }
    const void *getThread() const override { return nullptr; }
};
IOWorkLoop *IOWorkLoop::source;
IO80211WorkQueue *IO80211WorkQueue::source;
#define OSSafeReleaseNULL(v) do { if (v) { (v)->release(); (v)=nullptr; } } while (0)

struct Network {
    virtual bool createWorkLoop()=0;
    virtual bool createWorkQueue()=0;
    virtual IOWorkLoop *getWorkLoop() const=0;
    virtual IO80211WorkQueue *getWorkQueue() const=0;
};
struct Controller final : Network {
#include "NativeWorkers.inc"
    bool acquire() { return acquireWorkers(); }
    void close() { releaseWorkers(); }
};

int main() {
    IOWorkLoop worker;
    IO80211WorkQueue queue;
    Controller c;
    Network &network=c;
    assert(!c.acquire());
    IOWorkLoop::source=&worker;
    assert(!c.acquire() && !worker.references);
    IO80211WorkQueue::source=&queue;
    worker.threaded=false;
    assert(!c.acquire() && !worker.references && !queue.references);
    IOWorkLoop::source=&queue;
    assert(!c.acquire() && !queue.references);
    IOWorkLoop::source=&worker;
    worker.threaded=true;
    assert(c.acquire() && !c.acquire() && worker.references==1 && queue.references==1);
    assert(network.createWorkLoop() && network.createWorkQueue());
    assert(network.getWorkLoop()==&worker && network.getWorkLoop()->getThread());
    assert(network.getWorkQueue()==&queue && !queue.getThread());
    worker.threaded=false;
    assert(!network.createWorkLoop() && !network.createWorkQueue() && !network.getWorkLoop());
    c.close();
    c.close();
    assert(!worker.references && !queue.references && !network.getWorkLoop() && !network.getWorkQueue());
    puts("Network worker and threadless Wi-Fi queue stay distinct; allocation and thread loss rejected.");
}
