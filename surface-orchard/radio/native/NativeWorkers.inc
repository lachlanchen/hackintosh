// SPDX-License-Identifier: GPL-2.0-only
// IONetworkController::start applies thread policy to getWorkLoop()->getThread().
// IO80211WorkQueue has no dedicated thread on 24G720. Do not substitute it.
private:
    IOWorkLoop *networkLoop=nullptr;
    IO80211WorkQueue *wifiQueue=nullptr;

    bool workersReady() const {
        return networkLoop && wifiQueue && networkLoop!=wifiQueue && networkLoop->getThread();
    }
    void releaseWorkers() {
        OSSafeReleaseNULL(wifiQueue);
        OSSafeReleaseNULL(networkLoop);
    }
    bool acquireWorkers() {
        if (networkLoop || wifiQueue) return false;
        networkLoop=IOWorkLoop::workLoop();
        if (networkLoop) wifiQueue=IO80211WorkQueue::workQueue();
        if (workersReady()) return true;
        releaseWorkers();
        return false;
    }
public:
    bool createWorkLoop() override { return workersReady(); }
    bool createWorkQueue() override { return workersReady(); }
    IOWorkLoop *getWorkLoop() const override { return workersReady() ? networkLoop : nullptr; }
    IO80211WorkQueue *getWorkQueue() const override { return wifiQueue; }
