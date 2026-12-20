// SPDX-License-Identifier: GPL-2.0-only
// Called on the station gate only. A private station address can change
// between port creation and association. Never substitute a peer address.
    bool peerStationAddress(const uint8_t (&factory)[6],uint8_t (&out)[6]) const {
        if (stopped || !published || joins.faults || joins.writes!=joins.verified ||
            __builtin_memcmp(factory,mac,6) || (activeMac[0]&1) ||
            (__builtin_memcmp(activeMac,mac,6) && (!(activeMac[0]&2) || !joins.verified))) return false;
        __builtin_memcpy(out,activeMac,6);
        return true;
    }
