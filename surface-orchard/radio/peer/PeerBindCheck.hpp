// SPDX-License-Identifier: GPL-2.0-only
#pragma once
// Borrowed only for a synchronous bind turn (including runAction).
// The worker holds the owner pin until the last return.
struct OrchardPeerBindCheck {
    const void *owner;
    bool (*permitted)(const void *);
    bool current() const { return owner && permitted && permitted(owner); }
};
