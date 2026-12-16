// SPDX-License-Identifier: GPL-2.0-only
#pragma once

/* Internal discriminants, not Apple command numbers or wire layouts. */
enum orchard_sync_key {
    OrchardSyncEnable = 1, OrchardSyncParams = 2, OrchardSyncState = 4,
    OrchardSyncPresence = 8, OrchardSyncChannel = 16, OrchardSyncSequence = 32,
    OrchardSyncComplete = 63
};

enum { OrchardSequenceBytes = 400, OrchardActiveSequenceBytes = 12 + 16*12 };

enum orchard_change_progress { OrchardChangeInvalid, OrchardChangePending, OrchardChangeCanConfirm };

typedef struct {
    enum orchard_sync_key key;
    unsigned count;
    unsigned char bytes[OrchardSequenceBytes];
} orchard_sync_request;

static inline unsigned orchard_sync_size(enum orchard_sync_key key)
{
    switch (key) {
    case OrchardSyncEnable: return 12;
    case OrchardSyncParams:
    case OrchardSyncState: return 24;
    case OrchardSyncPresence:
    case OrchardSyncChannel: return 8;
    case OrchardSyncSequence: return OrchardSequenceBytes;
    default: return 0;
    }
}

/* Require the complete ABI span, but do not import inactive schedule
 * entries or the trailer into any kernel-side copy. */
static inline unsigned orchard_sync_active(enum orchard_sync_key key)
{
    return key==OrchardSyncSequence ? (unsigned)OrchardActiveSequenceBytes : orchard_sync_size(key);
}
