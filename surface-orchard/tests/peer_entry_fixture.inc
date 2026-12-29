// SPDX-License-Identifier: GPL-2.0-only
enum { kIOReturnCannotLock=21 };
struct IOCommandGate {
    using Action=IOWorkLoop::Action;
    OSObject *owner;
    IOWorkLoop *loop=nullptr;
    static inline bool fail=false;
    static IOCommandGate *commandGate(OSObject *owner) {
        return fail ? nullptr : new IOCommandGate{owner};
    }
    IOWorkLoop *getWorkLoop() const { return loop; }
    bool isEnabled() const { return loop && !loop->disabled; }
    IOReturn attemptAction(Action fn,void *a) {
        assert(isEnabled() && loop->source==this);
        ++loop->attempts;
        if (loop->blocked) {
            --loop->blocked;
            return kIOReturnCannotLock;
        }
        return loop->runAction(fn,owner,a,nullptr,nullptr,nullptr);
    }
    void release() { assert(!loop); delete this; }
};
inline IOReturn IO80211WorkQueue::addEventSource(IOCommandGate *s) {
    assert(s && !s->loop);
    if (noSource || source) return kIOReturnNotReady;
    s->loop=this;
    source=s;
    return kIOReturnSuccess;
}
inline IOReturn IO80211WorkQueue::removeEventSource(IOCommandGate *s) {
    assert(s && source==s && s->loop==this);
    s->loop=nullptr;
    source=nullptr;
    return kIOReturnSuccess;
}
