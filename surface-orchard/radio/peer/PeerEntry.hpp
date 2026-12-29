// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#ifdef KERNEL
#include <IOKit/IOCommandGate.h>
#endif

// A passive source for the first attended Wi-Fi turn. The pump owns
// it for its entire lifetime; never wait for a busy gate on the worker.
class OrchardPeerEntry final {
    IOCommandGate *gate=nullptr;
    IO80211WorkQueue *queue=nullptr;
    OSObject *owner=nullptr;
    uint64_t requested=0;
public:
    OrchardPeerEntry()=default;
    OrchardPeerEntry(const OrchardPeerEntry &)=delete;
    OrchardPeerEntry &operator=(const OrchardPeerEntry &)=delete;
    bool install(OSObject *card,IO80211WorkQueue *wifi) {
        if (!card || !wifi || gate || queue || requested) return false;
        auto *source=IOCommandGate::commandGate(card);
        if (!source) return false;
        if (wifi->addEventSource(source)!=kIOReturnSuccess) {
            source->release();
            return false;
        }
        wifi->retain();
        queue=wifi;
        gate=source;
        owner=card;
        return available();
    }
    bool available() const {
        return gate && queue && owner && gate->getWorkLoop()==queue && gate->isEnabled();
    }
    bool arm(uint64_t stamp) {
        if (!available() || requested || !stamp || stamp==UINT64_MAX) return false;
        requested=stamp;
        return true;
    }
#ifdef ORCHARD_PEER_TRY_SESSION
    // The worker already holds the registered port. Only its original
    // gate may be used for liveness checks; never issue another Start.
    bool attached(OSObject *card,IO80211WorkQueue *wifi) const {
        return requested && card==owner && queue==wifi && available();
    }
    bool holds(OSObject *card,IO80211WorkQueue *wifi,uint64_t now) const {
        return now>=requested && attached(card,wifi);
    }
#endif
    bool current(OSObject *card,IO80211WorkQueue *wifi,uint64_t now) const {
        return requested && now>=requested && now-requested<5000000000ULL &&
               card==owner && queue==wifi && available();
    }
    IOReturn attempt(IOCommandGate::Action action,void *arg) {
        return available() ? gate->attemptAction(action,arg) : kIOReturnNotReady;
    }
    void remove() {
        if (!gate) return;
        queue->removeEventSource(gate);
        OSSafeReleaseNULL(gate);
        OSSafeReleaseNULL(queue);
        owner=nullptr;
    }
};
