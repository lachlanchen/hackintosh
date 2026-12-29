// SPDX-License-Identifier: GPL-2.0-only
#pragma once
// Borrowed only for one synchronous turn. Keep a distinct ABI for
// the wider permit so a port cannot link with an older owner.
#ifdef ORCHARD_PEER_TRY_PUBLISH
struct OrchardBindPermit {
#else
struct OrchardPeerBindCheck {
#endif
    const void *owner;
    bool (*permitted)(const void *);
    bool current() const { return owner && permitted && permitted(owner); }
#ifdef ORCHARD_PEER_TRY_PUBLISH
    using Body=bool (*)(void *);
    void *turn;
    bool (*enter)(void *,const void *,Body,void *);
#endif
};
#ifdef ORCHARD_PEER_TRY_PUBLISH
using OrchardPeerBindCheck=OrchardBindPermit;
#endif
