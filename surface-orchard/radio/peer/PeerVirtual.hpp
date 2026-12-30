// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerTarget.h"
#if !defined(ORCHARD_PEER_CORE) || !defined(KERNEL)
#error "Isolated interface object only"
#endif
#include "NativeApple.hpp"
#include "IO80211AWDLProtocol.h"
#include "PeerGetters.hpp"
#include "PeerBSD.hpp"
#include "PeerGroups.h"
#include "PeerTemplate.hpp"
#ifdef ORCHARD_PEER_SETUP
#include "PeerSetup.hpp"
#endif
#ifdef ORCHARD_PEER_STANDBY
#include "PeerStandby.h"
#endif

namespace MarvellW8897MlanHost { struct Context; }

// Control callbacks run synchronously in the controller gate. In particular,
// an envelope supplied by the caller must independently establish both
// its span and direction; a protocol method has no length argument.
struct OrchardPeerCallbacks {
    bool (*current)(IO80211Controller *,const orchard_peer_registration &);
    OrchardPeerCall *call;
    MarvellW8897MlanHost::Context *host=nullptr;
    bool (*reply)(MarvellW8897MlanHost::Context *,const orchard_peer_registration &,
                  orchard_sync_key,uint64_t &,orchard_sync_request *)=nullptr;
    bool (*change)(MarvellW8897MlanHost::Context *,const orchard_peer_registration &,
                   bool,uint64_t &,const orchard_sync_request *)=nullptr;
    // The output callback runs off the gate with the port pinned. It may
    // copy, never consume or retain, the network stack's packet.
    bool (*output)(MarvellW8897MlanHost::Context *,const orchard_peer_registration &,mbuf_t)=nullptr;
    bool (*paired)(MarvellW8897MlanHost::Context *,const orchard_peer_registration &)=nullptr;
    bool (*groups)(MarvellW8897MlanHost::Context *,const orchard_peer_registration &,
                   const orchard_groups *,uint64_t &)=nullptr;
#ifdef ORCHARD_PEER_STANDBY
    bool (*standby)(IO80211Controller *,const orchard_peer_standby &,orchard_peer_standby *)=nullptr;
#ifdef ORCHARD_PEER_IDLE_QUERY
    bool (*idle)(IO80211Controller *,IO80211SkywalkInterface *,uint32_t)=nullptr;
#ifdef ORCHARD_PEER_FOLLOW
    bool (*selectPeer)(MarvellW8897MlanHost::Context *,const orchard_peer_registration &,
                       const orchard_follow_plan *)=nullptr;
#ifdef ORCHARD_PEER_REPEAT
    decltype(selectPeer) repeatPeer=nullptr;
#endif
#endif
#endif
#endif
};

class OrchardPeerInterface;
using OrchardPeerBase=OrchardPeerTiming<IO80211AWDLProtocol,OrchardPeerInterface>;

class OrchardPeerInterface final : public OrchardPeerBase {
    OSDeclareDefaultStructors(OrchardPeerInterface)
    friend class OrchardPeerPort;
    friend class OrchardPeerOwner;
    friend class OrchardPeerTiming<IO80211AWDLProtocol,OrchardPeerInterface>;
    friend class OrchardPeerSetters<IO80211AWDLProtocol,OrchardPeerInterface>;
    IO80211Controller *card=nullptr;
    IO80211WorkQueue *queue=nullptr;
    orchard_peer_registration binding{};
#ifdef ORCHARD_PEER_STANDBY
    // Immutable for the BSD lifetime, including an off-gate address check.
    orchard_peer_standby standby{};
    bool initializePort(IO80211Controller *,IO80211WorkQueue *,OrchardPeerCallbacks);
    bool configureStandby(IO80211Controller *,const orchard_peer_standby &,OrchardPeerCallbacks);
#endif
    bool attachmentCurrent() const {
#ifdef ORCHARD_PEER_STANDBY
        if (standby.adapter && !binding.adapter)
            return queue && queue->inGate() && !closed && card && !isInactive() &&
                ops.standby && ops.standby(card,standby,nullptr);
#endif
        return current();
    }
    const uint8_t *portAddress(unsigned slot) const {
#ifdef ORCHARD_PEER_STANDBY
        if (standby.adapter) return standby.local[slot];
#endif
        return binding.local[slot];
    }
#ifdef ORCHARD_PEER_RELAY
    bool stationAddress(uint8_t (&out)[6]) const {
        if (!queue || !queue->inGate() || !card || closed || isInactive()) return false;
        if (standby.adapter && !binding.adapter) {
            orchard_peer_standby live{};
            if (!ops.standby || !ops.standby(card,standby,&live)) return false;
            memcpy(out,live.local[0],6);
            return true;
        }
        if (!current()) return false;
        memcpy(out,binding.local[0],6);
        return true;
    }
#endif
    OrchardPeerCallbacks ops{};
#ifdef ORCHARD_PEER_IDLE_QUERY
    bool namedIdle(int command=APPLE80211_IOC_AWDL_SYNC_ENABLED,uint32_t events=0) {
        return queue && queue->inGate() && card && !closed &&
            !isCommandProhibited(command) && ops.idle && ops.idle(card,this,events);
    }
#endif
    OrchardPeerTemplate syncTemplate;
    OrchardPeerIndication indication;
    void clearTemplates() { syncTemplate.clear(); indication.clear(); }
    bool templateAllowed() { return current() && !isCommandProhibited(151) && current(); }
    bool indicationAllowed(unsigned command) {
        using MI=OrchardIndicationFormat;
        return (command==MI::immediate || command==MI::scheduled) &&
            current() && !isCommandProhibited(static_cast<int>(command)) && current();
    }
    IOReturn applyIndication(apple80211_awdl_oob_request *p,unsigned command) {
        if (!queue || !queue->inGate()) return kIOReturnNotReady;
        const bool ok=indication.consume(p,[this,command] {
            return indication.saved.command==command && indicationAllowed(command);
        });
        return ok ? kIOReturnSuccess : kIOReturnNotReady;
    }
    bool closed=false;
    bool current() const;
    IOReturn invokeTiming(orchard_sync_request &,bool);
    bool permitted(orchard_sync_key);
    bool matchesEnvelope(orchard_sync_key,const void *,unsigned,OrchardPeerCall::Receipt &);
    bool matchesOutput(orchard_sync_key,void *,unsigned,OrchardPeerCall::Receipt &);
    bool readSync(orchard_sync_key,uint64_t &,orchard_sync_request *);
    IOReturn commitSync(const orchard_sync_request &,const OrchardPeerCall::Receipt &);
public:
    bool configure(IO80211Controller *,const orchard_peer_registration &,OrchardPeerCallbacks);
    bool inspect(IO80211SkywalkInterface *,orchard::wifi::PeerPortReport &);
    bool withdraw();
    void free() override;
    IOReturn setMacAddress(ether_addr &) override;
    IOReturn setAWDL_OOB_REQUEST(apple80211_awdl_oob_request *p) override {
        return applyIndication(p,OrchardIndicationFormat::immediate);
    }
    IOReturn setAWDL_OOB_AUTO_REQUEST(apple80211_awdl_oob_request *p) override {
        return applyIndication(p,OrchardIndicationFormat::scheduled);
    }
    IOReturn setAWDL_SYNC_FRAME_TEMPLATE(apple80211_awdl_sync_frame_template *p) override {
        if (!queue || !queue->inGate()) return kIOReturnNotReady;
        return syncTemplate.consume(p,[this]{ return templateAllowed(); }) ?
            kIOReturnSuccess : kIOReturnNotReady;
    }
#ifdef ORCHARD_PEER_SETUP
#include "PeerSetupMethods.inc"
#endif
#include "PeerUnsupported.inc"
};
