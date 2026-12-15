// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#if !defined(ORCHARD_PEER_FIXTURE) || !defined(KERNEL)
#error "Isolated interface object only"
#endif
#include "NativeApple.hpp"
#include "IO80211AWDLProtocol.h"
#include "PeerGetters.hpp"
#include "PeerBSD.hpp"

namespace MarvellW8897MlanHost { struct Context; }

// All callbacks run synchronously in the controller gate. In particular,
// an envelope supplied by the caller must independently establish both
// its span and direction; a protocol method has no length argument.
struct OrchardPeerCallbacks {
    bool (*current)(IO80211Controller *,const orchard_peer_registration &);
    // Non-null last argument requests the original, staged SET ticket.
    bool (*envelope)(IO80211Controller *,orchard_sync_key,const void *,unsigned,bool,uint64_t *);
    MarvellW8897MlanHost::Context *host=nullptr;
    bool (*reply)(MarvellW8897MlanHost::Context *,const orchard_peer_registration &,
                  orchard_sync_key,uint64_t &,orchard_sync_request *)=nullptr;
    bool (*change)(MarvellW8897MlanHost::Context *,const orchard_peer_registration &,
                   bool,uint64_t &,const orchard_sync_request *)=nullptr;
};

class OrchardPeerInterface;
using OrchardPeerBase=OrchardPeerTiming<IO80211AWDLProtocol,OrchardPeerInterface>;

class OrchardPeerInterface final : public OrchardPeerBase {
    OSDeclareDefaultStructors(OrchardPeerInterface)
    friend class OrchardPeerPort;
    friend class OrchardPeerTiming<IO80211AWDLProtocol,OrchardPeerInterface>;
    friend class OrchardPeerSetters<IO80211AWDLProtocol,OrchardPeerInterface>;
    IO80211Controller *card=nullptr;
    IO80211WorkQueue *queue=nullptr;
    orchard_peer_registration binding{};
    OrchardPeerCallbacks ops{};
    bool closed=false;
    bool current() const;
    bool permitted(orchard_sync_key);
    bool matchesEnvelope(orchard_sync_key,const void *,unsigned,uint64_t &);
    bool matchesOutput(orchard_sync_key,void *,unsigned);
    bool readSync(orchard_sync_key,uint64_t &,orchard_sync_request *);
    IOReturn commitSync(const orchard_sync_request &,uint64_t);
public:
    bool configure(IO80211Controller *,const orchard_peer_registration &,OrchardPeerCallbacks);
    bool inspect(IO80211SkywalkInterface *,orchard::wifi::PeerPortReport &);
    bool withdraw();
    void free() override;
    IOReturn setMacAddress(ether_addr &) override;
#include "PeerUnsupported.inc"
};
