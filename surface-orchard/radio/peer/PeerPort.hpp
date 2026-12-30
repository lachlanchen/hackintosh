// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerTarget.h"
#ifdef ORCHARD_PEER_BIND_GUARD
#include "PeerBindCheck.hpp"
#endif
#ifndef ORCHARD_PEER_CORE
#error "No peer port in the station target"
#endif
#ifdef KERNEL
#include <IOKit/IOLocks.h>
#endif

// The port owns a different ifnet, not a second station. Never route a
// peer packet, multicast command or link change to the controller's STA.
class OrchardPeerPort final : public IOEthernetInterface {
    OSDeclareDefaultStructors(OrchardPeerPort)
    friend class OrchardPeerOwner;
    enum class Step { inspect, publish, withdraw };
    OrchardPeerInterface *peer=nullptr;
    IO80211SkywalkInterface *station=nullptr;
    uint8_t address[6]{};
    IORecursiveLock *turnLock=nullptr;
#ifdef ORCHARD_PEER_REPLY
    // Pin the input side until the consuming callback returns. When both
    // locks are needed the order is Delivery, then Turn; output uses Turn only.
    IORecursiveLock *deliveryLock=nullptr;
    bool delivering=false;
    class Delivery {
        OrchardPeerPort *held=nullptr;
    public:
        explicit Delivery(OrchardPeerPort &,bool wait=false);
        ~Delivery();
        Delivery(const Delivery &)=delete;
        Delivery &operator=(const Delivery &)=delete;
        explicit operator bool() const { return held!=nullptr; }
        bool owns(const OrchardPeerPort *p) const { return p && held==p; }
    };
#endif
    // Only BSD's final detach thread may wait. Every producer, including
    // the owner in the Wi-Fi gate, takes a non-blocking turn. Reject
    // same-thread reentry even though the underlying mutex permits it.
    class Turn {
        OrchardPeerPort *held=nullptr;
#ifdef ORCHARD_PEER_BIND_GUARD
        void release();
#endif
    public:
        explicit Turn(OrchardPeerPort &,bool wait=false);
        ~Turn();
        Turn(const Turn &)=delete;
        Turn &operator=(const Turn &)=delete;
        explicit operator bool() const { return held!=nullptr; }
#ifdef ORCHARD_PEER_BIND_GUARD
#ifdef ORCHARD_PEER_REPLY
        bool handoffInput(const Delivery &delivery) {
            if (!delivery.owns(held) || !held->published()) return false;
            release();
            return true;
        }
#endif
        bool handoff(Step,OrchardPeerBindCheck,ifnet_t &);
#ifdef ORCHARD_PEER_EARLY_MAC
        void addressChild();
#endif
#endif
    };
    bool attached=false,closed=false,busy=false,claimed=false,prepared=false,baseAttached=false;
    bool accepted=false;
    uint64_t flagSerial=0,running=0;
#ifdef ORCHARD_PEER_INTENT
    uint64_t pendingUp=0;
    bool requestedUp(ifnet_t,uint64_t) const;
    void resumeRequested();
#endif
    uint64_t groupSerial=0,groupsQueued=0;
    // Identity only. Always borrow a fresh handle from the stack for use.
    ifnet_t assigned=nullptr;
    unsigned index=0,unit=0;
    bool paired(ifnet_t) const;
    bool online(ifnet_t) const;
    bool groupsCurrent() const;
    bool syncGroups(ifnet_t,uint64_t,bool);
    SInt32 groupCommand(IONetworkController *,void *);
    void allowOutput() { __atomic_store_n(&accepted,true,__ATOMIC_RELEASE); }
    UInt32 enqueue(mbuf_t,void *);
#ifdef ORCHARD_PEER_BIND_GUARD
    IOReturn gated(Step,const OrchardPeerBindCheck * = nullptr);
#else
    IOReturn gated(Step);
#endif
    bool eligible(ifnet_t,Step);
#ifdef ORCHARD_PEER_RELAY
    // Only the serialized worker advances this port. No borrowed ifnet
    // survives between steps; the stack owns both endpoint lifetimes.
    enum class Bind : UInt32 { pending, registered, addressed, prepared };
    Bind bindingStep=Bind::pending;
    unsigned mainIndex=0;
    uint8_t checkedStation[6]{};
#ifdef ORCHARD_PEER_EARLY_MAC
    ifnet_t originalMain=nullptr; // identity only, never dereferenced off the Wi-Fi gate
    uint64_t addressStart=0;
    bool addressing=false;
    bool attachingChild(ifnet_t) const;
#endif
    bool registered() const;
#ifdef ORCHARD_PEER_BIND_GUARD
#ifdef ORCHARD_PEER_CHILD_ID
    bool originalChild(ifnet_t) const;
#endif
    bool sameChild(ifnet_t) const;
    bool bindRegistered(UInt32 &,OrchardPeerBindCheck);
#else
    bool bindRegistered(UInt32 &);
#endif
#endif
public:
#ifdef ORCHARD_PEER_EARLY_MAC
    bool configure(OrchardPeerInterface *,IO80211SkywalkInterface *,uint64_t);
#else
    bool configure(OrchardPeerInterface *,IO80211SkywalkInterface *);
#endif
    bool published() const {
        return __atomic_load_n(&attached,__ATOMIC_ACQUIRE) &&
#ifdef ORCHARD_PEER_BIND_GUARD
               registered() &&
#endif
               !__atomic_load_n(&closed,__ATOMIC_ACQUIRE);
    }
    bool quiesce();
    bool drained() const {
#ifdef ORCHARD_PEER_REPLY
        if (__atomic_load_n(&delivering,__ATOMIC_ACQUIRE)) return false;
#endif
        return __atomic_load_n(&closed,__ATOMIC_ACQUIRE) && !__atomic_load_n(&busy,__ATOMIC_ACQUIRE) &&
#ifdef ORCHARD_PEER_EARLY_MAC
            !__atomic_load_n(&addressing,__ATOMIC_ACQUIRE) &&
#endif
            !__atomic_load_n(&attached,__ATOMIC_ACQUIRE) && !__atomic_load_n(&baseAttached,__ATOMIC_ACQUIRE);
    }
    const char *getNamePrefix() const override { return "awdl"; }
    IOService *getProvider() const override;
    bool registerOutputHandler(OSObject *,IOOutputAction) override;
    SInt32 performCommand(IONetworkController *,unsigned long,void *,void *) override;
    bool initIfnetParams(struct ifnet_init_params *) override;
    IOReturn attachToDataLinkLayer(IOOptionBits,void *) override;
    void detachFromDataLinkLayer(IOOptionBits,void *) override;
    void free() override;
};
